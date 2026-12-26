# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Host tests for DM32-packet's mode-neutral packet code (src/pkt). `make test` builds and runs them all.
CC ?= cc
CXX ?= c++
CFLAGS = -O1 -g -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined
CXXFLAGS = -O1 -g -std=c++14 -w -fsanitize=address,undefined
B = build
# ASan loops on DEADLYSIGNAL under this WSL 6.18 kernel without ASLR off (see DM32-dstar's Makefile)
RUN ?= setarch -R

# The pin's hal/ and core/, unpatched (tools/prepare.sh)
RF ?= ../build/rf-pin
# libil2p (the deps/libil2p submodule): IL2P and its bit-stream receiver, with their own tests there
IL2P = ../deps/libil2p/src
PKT_H = $(wildcard ../src/pkt/*.h) $(wildcard $(IL2P)/*.h)
# A RadioFoundry-shaped tree: src/pkt and libil2p as core/pkt beside RadioFoundry's own core/air, core/dsp and hal
T = $(B)/tree

.PHONY: test clean
test: $(B)/test_mode $(B)/test_mode_afsk $(B)/test_air $(B)/test_audio $(B)/test_link $(B)/test_term $(B)/test_mail \
		$(B)/test_g3ruh $(B)/test_qpsk_channel $(B)/test_wps $(B)/test_wpschat $(B)/test_emoji $(B)/test_cterm $(B)/test_bt $(B)/test_pocsag $(B)/test_pager
	$(RUN) $(B)/test_qpsk_channel
	$(RUN) $(B)/test_g3ruh
	$(RUN) $(B)/test_link
	$(RUN) $(B)/test_term
	$(RUN) $(B)/test_mail
	$(RUN) $(B)/test_wps
	$(RUN) $(B)/test_wpschat
	$(RUN) $(B)/test_cterm
	$(RUN) $(B)/test_bt
	$(RUN) $(B)/test_emoji
	$(RUN) $(B)/test_pocsag
	$(RUN) $(B)/test_pager
	$(RUN) $(B)/test_pager restart
	$(RUN) $(B)/test_mode
	$(RUN) $(B)/test_mode_afsk
	$(RUN) $(B)/test_air
	$(RUN) $(B)/test_audio
	$(MAKE) caps

# core/air copied, with the patches' core/air changes applied (the framer's level tracking)
AIR_PATCHES = $(shell grep -l '^diff --git a/core/air/' ../patches/*.patch)
$(T)/.linked: $(AIR_PATCHES)
	rm -rf $(T)/core/air && mkdir -p $(T)/core
	ln -sfn $(abspath $(RF))/hal $(T)/hal
	cp -r $(RF)/core/air $(T)/core/air
	for p in $(AIR_PATCHES); do awk '/^diff --git /{on = index($$0, " a/core/air/") > 0} on' $$p | \
		patch -s -p1 -d $(T) || exit 1; done
	ln -sfn $(abspath $(RF))/core/dsp $(T)/core/dsp
	ln -sfn $(abspath $(RF))/core/config.h $(T)/core/config.h	# the build switches core/air reads (their defaults)
	touch $@

# RadioFoundry's AFSK modem and HDLC framing with the patches' changes to them: 0001's raw bit hook (AFSK 1200 IL2P),
# the G3RUH patch's frame minimum (U and S frames)
APRS_SRC = $(T)/core/aprs/afsk.c $(T)/core/aprs/hdlc.c $(T)/core/aprs/ax25.c
APRS_PATCHES = $(shell grep -l '^diff --git a/core/aprs/\(afsk\|hdlc\|ax25\)\.[ch] ' ../patches/*.patch)
$(T)/core/aprs/.patched: $(APRS_PATCHES) $(T)/.linked
	rm -rf $(T)/core/aprs && mkdir -p $(T)/core/aprs
	cp $(RF)/core/aprs/afsk.[ch] $(RF)/core/aprs/hdlc.[ch] $(RF)/core/aprs/ax25.[ch] $(T)/core/aprs/
	for p in $(APRS_PATCHES); do awk '/^diff --git /{on = ($$0 ~ / a\/core\/aprs\/(afsk|hdlc|ax25)\.[ch] /)} on' $$p | \
		patch -s -p1 -d $(T) || exit 1; done
	touch $@

# Copied, not linked: "../air/..." from a linked directory would resolve beside its real path
$(T)/core/pkt/.copied: $(wildcard ../src/pkt/*) $(wildcard $(IL2P)/*) $(T)/.linked
	rm -rf $(T)/core/pkt && mkdir -p $(T)/core/pkt && cp ../src/pkt/* $(IL2P)/*.c $(IL2P)/*.h $(T)/core/pkt/
	touch $@

$(B)/test_air: test_air.c $(T)/core/pkt/.copied $(T)/core/aprs/.patched
	$(CC) $(CFLAGS) -I$(T) -I$(T)/core -o $@ test_air.c $(T)/core/pkt/pkt_air.c $(T)/core/pkt/il2p.c \
		$(T)/core/pkt/pkt_gfsk.c $(T)/core/pkt/pkt_il2p_rx.c $(T)/core/pkt/pkt_g3ruh.c \
		$(T)/core/aprs/hdlc.c $(T)/core/aprs/ax25.c \
		$(T)/core/air/air_framer.c $(T)/core/air/air_softmodem.c $(T)/core/air/air_softmodem_tx.c -lm

# The decode ladders (tools/fsk_ladder.sh): test_air's code at -O2 without the sanitizers
$(B)/ladder: test_air.c $(T)/core/pkt/.copied $(T)/core/aprs/.patched
	$(CC) -O2 -g -std=c11 -Wall -Wextra -Werror $(LADDER_CFLAGS) -I$(T) -I$(T)/core -o $@ test_air.c $(T)/core/pkt/pkt_air.c \
		$(T)/core/pkt/il2p.c $(T)/core/pkt/pkt_gfsk.c $(T)/core/pkt/pkt_il2p_rx.c $(T)/core/pkt/pkt_g3ruh.c \
		$(T)/core/aprs/hdlc.c $(T)/core/aprs/ax25.c \
		$(T)/core/air/air_framer.c $(T)/core/air/air_softmodem.c $(T)/core/air/air_softmodem_tx.c -lm

# G3RUH (src/pkt/pkt_g3ruh.c): scrambler, NRZI, HDLC, bursts, and pdn-soundmodem's fsk9600 samples
$(B)/test_g3ruh: test_g3ruh.c $(T)/core/pkt/.copied $(T)/core/aprs/.patched
	$(CC) $(CFLAGS) -I$(T) -I$(T)/core -o $@ test_g3ruh.c $(T)/core/pkt/pkt_g3ruh.c $(T)/core/pkt/pkt_gfsk.c \
		$(T)/core/pkt/pkt_il2p_rx.c $(T)/core/pkt/il2p.c $(T)/core/aprs/hdlc.c $(T)/core/aprs/ax25.c -lm

$(B)/test_audio: test_audio.c $(T)/core/pkt/.copied $(T)/core/aprs/.patched
	$(CC) $(CFLAGS) -I$(T) -I$(T)/core -o $@ test_audio.c $(T)/core/pkt/pkt_gfsk.c $(T)/core/pkt/pkt_qpsk.c \
		$(T)/core/pkt/pkt_il2p_rx.c $(T)/core/pkt/pkt_afsk_il2p.c $(T)/core/pkt/il2p.c $(APRS_SRC) -lm

# QPSK 3600's receiver on simulated FM channels (flat, mic to speaker, the HR_C7000 capture's measured response) and
# on real captures (tests/qpsk/). `make qpsk-sweep` prints frames decoded against CNR (N=50 a point; WAVDIR=dir also
# writes each point's audio, for pdn-soundmodem's decoder: tools/qpsk_pdn.sh)
QPSK_SRC = ../src/pkt/pkt_qpsk.c $(IL2P)/pkt_il2p_rx.c $(IL2P)/il2p.c
$(B)/test_qpsk_channel: test_qpsk_channel.c qpsk/cap_bad_fir.h $(QPSK_SRC) $(PKT_H)
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -I$(IL2P) -I. -o $@ test_qpsk_channel.c $(QPSK_SRC) -lm

$(B)/qpsk_sweep: test_qpsk_channel.c qpsk/cap_bad_fir.h $(QPSK_SRC) $(PKT_H)
	mkdir -p $(B)
	$(CC) -O2 -g -std=c11 -Wall -Wextra -Werror -I../src/pkt -I$(IL2P) -I. -o $@ test_qpsk_channel.c $(QPSK_SRC) -lm

N ?= 50
.PHONY: qpsk-sweep
qpsk-sweep: $(B)/qpsk_sweep
	$(if $(WAVDIR),mkdir -p $(WAVDIR))
	$(B)/qpsk_sweep sweep $(N) $(WAVDIR)

# Corpus decoder (tools/corpus_check.py): no sanitizers, it only reads audio
$(B)/decode_raw: decode_raw.c $(T)/core/pkt/.copied $(T)/core/aprs/.patched
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror -I$(T) -I$(T)/core -o $@ decode_raw.c $(T)/core/pkt/pkt_gfsk.c \
		$(T)/core/pkt/pkt_afsk_il2p.c $(APRS_SRC) $(T)/core/pkt/pkt_g3ruh.c \
		$(T)/core/pkt/pkt_qpsk.c $(T)/core/pkt/pkt_il2p_rx.c $(T)/core/pkt/pkt_air.c $(T)/core/pkt/il2p.c \
		$(T)/core/air/air_framer.c $(T)/core/air/air_softmodem.c $(T)/core/air/air_softmodem_tx.c

# AX.25 connected mode (src/pkt/ax25_link.c): portable, no RadioFoundry
$(B)/test_link: test_link.c ../src/pkt/ax25_link.c ../src/pkt/ax25_link.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -o $@ test_link.c ../src/pkt/ax25_link.c

# The TNC2-like terminal (src/pkt/pkt_term.c): portable
$(B)/test_term: test_term.c ../src/pkt/pkt_term.c ../src/pkt/pkt_term.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -o $@ test_term.c ../src/pkt/pkt_term.c

# The BPQ-style mail client (src/pkt/pkt_mail.c): portable
$(B)/test_mail: test_mail.c ../src/pkt/pkt_mail.c ../src/pkt/pkt_mail.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -o $@ test_mail.c ../src/pkt/pkt_mail.c

# The WhatsPac client (src/pkt/pkt_wps.c, pkt_json.c, pkt_deflate.c, tinf): portable; fed WPS's own frames
# (tests/wps/fixtures, from tests/wps_capture.py)
WPS_SRC = ../src/pkt/pkt_wps.c ../src/pkt/pkt_json.c ../src/pkt/pkt_deflate.c ../src/pkt/pkt_inflate.c \
	../src/pkt/tinfzlib.c ../src/pkt/tinf_adler32.c
$(B)/test_wps: test_wps.c $(WPS_SRC) $(PKT_H) $(wildcard wps/fixtures/*.bin)
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -o $@ test_wps.c $(WPS_SRC)

# The serial chat client (src/pkt/pkt_cterm.c) on a fake source
$(B)/test_cterm: test_cterm.c ../src/pkt/pkt_cterm.c ../src/pkt/pkt_cterm.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -o $@ test_cterm.c ../src/pkt/pkt_cterm.c

# KISS over Bluetooth (src/pkt/pkt_bt.c) on a fake module
$(B)/test_bt: test_bt.c ../src/pkt/pkt_bt.c ../src/pkt/pkt_bt.h bt/config.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -DCONFIG_PKT_BT=1 -Ibt -I../src/pkt -o $@ test_bt.c ../src/pkt/pkt_bt.c

# The chats on top of a session (src/pkt/pkt_wpschat.c), on the same fixtures
$(B)/test_wpschat: test_wpschat.c ../src/pkt/pkt_wpschat.c ../src/pkt/pkt_wpschat.h ../src/pkt/pkt_emoji.c $(WPS_SRC) \
		$(PKT_H) $(wildcard wps/fixtures/*.bin)
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -o $@ test_wpschat.c ../src/pkt/pkt_wpschat.c ../src/pkt/pkt_emoji.c $(WPS_SRC)

# Emoji and emoticons (src/pkt/pkt_emoji.c)
$(B)/test_emoji: test_emoji.c ../src/pkt/pkt_emoji.c ../src/pkt/pkt_emoji.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -o $@ test_emoji.c ../src/pkt/pkt_emoji.c

# The pager's POCSAG receiver (src/pkt/pkt_pocsag.c), on pages from the test encoder through a simulated FM channel
$(B)/test_pocsag: test_pocsag.c ../src/pkt/pkt_pocsag.c ../src/pkt/pkt_pocsag.h ../src/pkt/pkt_pocsag_tx.c ../src/pkt/pkt_pocsag_tx.h
	mkdir -p $(B)
	$(CC) $(filter-out -std=c11,$(CFLAGS)) -std=gnu11 -o $@ test_pocsag.c ../src/pkt/pkt_pocsag.c ../src/pkt/pkt_pocsag_tx.c -lm

# The pager's store and DAPNET's rubrics (src/pkt/pkt_pager.c, pkt_rubric.c), the firmware around them stubbed
$(B)/test_pager: test_pager.c ../src/pkt/pkt_pager.c ../src/pkt/pkt_rubric.c ../src/pkt/pkt_pager.h ../src/pkt/pkt_rubric.h \
		../src/pkt/pkt_pocsag.h $(wildcard pager_stub/*.h pager_stub/*/*.h)
	mkdir -p $(B)
	$(CC) $(filter-out -std=c11,$(CFLAGS)) -std=gnu11 -Ipager_stub -I../src -o $@ test_pager.c ../src/pkt/pkt_pager.c \
		../src/pkt/pkt_rubric.c

# The link layer behind a KISS TCP server, for the LinBPQ interop (tests/link_bpq.py)
$(B)/link_kiss_peer: link_kiss_peer.c ../src/pkt/ax25_link.c ../src/pkt/ax25_link.h
	mkdir -p $(B)
	$(CC) -O2 -g -std=c11 -Wall -Wextra -Werror -I../src/pkt -o $@ link_kiss_peer.c ../src/pkt/ax25_link.c

# The radio's own captures of C4FSK frames from an MMDVM_HS hat (debug link tap, 16-bit, 8 kHz), through air_softmodem
# and air_framer as the radio runs them: each must decode the frames it holds. live_bad1 and live_bad2 are I frames
# with P=1 the radio lost before the framer tracked the levels (two inner symbols read as outer ones, header RS failed).
# And each through pkt_gfsk's 4-level receiver at 8 kHz, 9600CI's tap receiver with CONFIG_PKT_C4_TAP (patch 0072).
# g3ruh_hat.s16: the hat's 9600 G3RUH (a NODES frame) as radio 1's 24 kHz tap gave it (image p76diag, 2026-12-09),
# hot (+-19,000 counts, peaks clipping): the receiver of 0f47458 lost it (its timing error limited at 16,383 counts).
# c4tap_noise.s16: radio 1's 8 kHz tap (p77diagtap) with the squelch open and no transmission in it (none of the 12
# 9600CI captures of 2026-12-09 holds a burst: the one-shot ring runs from its arm, not around a frame): no frames
# from either receiver
CAPS = live_bad0.s16:1 live_bad1.s16:1 live_bad2.s16:1 c4copy_frames.s8:4 c4copy_p1.s8:6
$(B)/decode_air_s8: decode_air_s8.c $(T)/core/pkt/.copied
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror -I$(T) -I$(T)/core -o $@ decode_air_s8.c $(T)/core/pkt/pkt_air.c \
		$(T)/core/pkt/il2p.c $(T)/core/pkt/pkt_gfsk.c $(T)/core/pkt/pkt_il2p_rx.c \
		$(T)/core/air/air_framer.c $(T)/core/air/air_softmodem.c $(T)/core/air/air_softmodem_tx.c -lm

.PHONY: caps
caps: $(B)/decode_air_s8 $(B)/decode_raw
	@got=$$($(B)/decode_raw g3ruh < caps/g3ruh_hat.s16 | sed -n 's/^frames: \([0-9]*\).*/\1/p'); \
	if [ "$$got" -ge 1 ]; then echo "PASS caps/g3ruh_hat.s16: $$got frames"; \
	else echo "FAIL caps/g3ruh_hat.s16: $$got frames, want 1"; exit 1; fi
	@a=$$($(B)/decode_air_s8 caps/c4tap_noise.s16 c4tap | sed -n 's/^c4tap: \([0-9]*\) frames.*/\1/p'); \
	b=$$($(B)/decode_air_s8 caps/c4tap_noise.s16 c4fsk 0 | sed -n 's/^cpk=0: \([0-9]*\) frames.*/\1/p'); \
	if [ "$$a$$b" = 00 ]; then echo "PASS caps/c4tap_noise.s16: no frames from open-squelch noise"; \
	else echo "FAIL caps/c4tap_noise.s16: $$a (tap) and $$b (soft modem) frames from noise"; exit 1; fi
	@fail=0; for c in $(CAPS); do f=$${c%%:*}; want=$${c##*:}; \
		got=$$($(B)/decode_air_s8 caps/$$f c4fsk 5500 | sed -n 's/^cpk=[0-9]*: \([0-9]*\) frames.*/\1/p'); \
		if [ "$$got" -ge "$$want" ]; then echo "PASS caps/$$f: $$got frames"; \
		else echo "FAIL caps/$$f: $$got frames, want $$want"; fail=1; fi; \
		got=$$($(B)/decode_air_s8 caps/$$f c4tap | sed -n 's/^c4tap: \([0-9]*\) frames.*/\1/p'); \
		if [ "$$got" -ge "$$want" ]; then echo "PASS caps/$$f (pkt_gfsk tap): $$got frames"; \
		else echo "FAIL caps/$$f (pkt_gfsk tap): $$got frames, want $$want"; fail=1; fi; done; exit $$fail

# The link layer against ax25sdl's golden traces: AX.25 2.2 exchanges whose expected frames come from the spec's prose
# (packet-net/ax25sdl, ref/ax25sdl from tools/fetch-refs.sh; tests/sdl_traces.py says which apply to our 2.0 link)
AX25SDL ?= ../ref/ax25sdl
$(B)/sdl_driver: sdl_driver.c ../src/pkt/ax25_link.c ../src/pkt/ax25_link.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -o $@ sdl_driver.c ../src/pkt/ax25_link.c

sdl-traces: $(B)/sdl_driver
	python3 sdl_traces.py $(B)/sdl_driver $(AX25SDL)/traces

.PHONY: interop-bpq interop-mail interop-wps sdl-traces
interop-bpq: $(B)/link_kiss_peer
	python3 link_bpq.py $(B)/link_kiss_peer

# The mail client against LinBPQ's BBS (tests/mail_bpq.py)
$(B)/mail_bpq: mail_bpq.c ../src/pkt/ax25_link.c ../src/pkt/pkt_mail.c ../src/pkt/ax25_link.h ../src/pkt/pkt_mail.h
	mkdir -p $(B)
	$(CC) -O2 -g -std=c11 -Wall -Wextra -Werror -I../src/pkt -o $@ mail_bpq.c ../src/pkt/ax25_link.c ../src/pkt/pkt_mail.c

interop-mail: $(B)/mail_bpq
	python3 mail_bpq.py $(B)/mail_bpq

# The WhatsPac client against a real WPS behind LinBPQ (tests/wps_bpq.py; WPS from tools/fetch-refs.sh wps, or WPS_DIR=)
$(B)/wps_bpq: wps_bpq.c ../src/pkt/ax25_link.c $(WPS_SRC) ../src/pkt/ax25_link.h ../src/pkt/pkt_wps.h
	mkdir -p $(B)
	$(CC) -O2 -g -std=c11 -Wall -Wextra -Werror -I../src/pkt -o $@ wps_bpq.c ../src/pkt/ax25_link.c $(WPS_SRC)

interop-wps: $(B)/wps_bpq
	python3 wps_bpq.py $(B)/wps_bpq

$(B)/test_mode: test_mode.c ../src/pkt/pkt_mode.c ../src/pkt/pkt_mode.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -o $@ test_mode.c ../src/pkt/pkt_mode.c

# A radio with AFSK 1200 only (CONFIG_PKT_NON_AFSK=n: the DM-1701)
$(B)/test_mode_afsk: test_mode_afsk.c ../src/pkt/pkt_mode.c ../src/pkt/pkt_mode.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -DCONFIG_PKT_NON_AFSK=0 -o $@ test_mode_afsk.c ../src/pkt/pkt_mode.c

clean:
	rm -rf $(B)

# Key-ups of several frames (frame 1 after 300 ms, the rest after 30 ms or our 4-byte gap): NK key-ups a point;
# WAVDIR=dir also writes each point's audio, for pdn-soundmodem's decoder (tools/qpsk_pdn_keyup.sh)
NK ?= 12
.PHONY: qpsk-keyup
qpsk-keyup: $(B)/qpsk_sweep
	$(if $(WAVDIR),mkdir -p $(WAVDIR))
	$(B)/qpsk_sweep keyup $(NK) $(if $(WAVDIR),$(WAVDIR),-)
