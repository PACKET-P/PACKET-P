# Host tests for DM32-packet's mode-neutral packet code (src/pkt). `make test` builds and runs them all.
CC ?= cc
CXX ?= c++
CFLAGS = -O1 -g -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined
CXXFLAGS = -O1 -g -std=c++14 -w -fsanitize=address,undefined
B = build
MMDVM = ../ref/MMDVM-TNC
# ASan loops on DEADLYSIGNAL under this WSL 6.18 kernel without ASLR off (see DM32-dstar's Makefile)
RUN ?= setarch -R

RF ?= ../../RadioFoundry
PKT = ../src/pkt/il2p.c
PKT_H = $(wildcard ../src/pkt/*.h)
# A RadioFoundry-shaped tree: src/pkt as core/pkt beside RadioFoundry's own core/air, core/dsp and hal
T = $(B)/tree

.PHONY: test clean
test: $(B)/test_il2p $(B)/test_mode $(B)/test_air $(B)/test_audio $(B)/test_link $(B)/test_term
	$(RUN) $(B)/test_link
	$(RUN) $(B)/test_term
	$(RUN) $(B)/test_mode
	$(RUN) $(B)/test_il2p
	$(RUN) $(B)/test_air
	$(RUN) $(B)/test_audio

$(T)/.linked:
	mkdir -p $(T)/core
	ln -sfn $(abspath $(RF))/hal $(T)/hal
	ln -sfn $(abspath $(RF))/core/air $(T)/core/air
	ln -sfn $(abspath $(RF))/core/dsp $(T)/core/dsp
	touch $@

# RadioFoundry's AFSK modem with patch 0001 (the raw bit hook), for AFSK 1200 IL2P
APRS_SRC = $(T)/core/aprs/afsk.c $(T)/core/aprs/hdlc.c $(T)/core/aprs/ax25.c
$(T)/core/aprs/.patched: ../patches/0001-afsk-raw-bit-hook.patch $(T)/.linked
	rm -rf $(T)/core/aprs && mkdir -p $(T)/core/aprs
	cp $(RF)/core/aprs/afsk.[ch] $(RF)/core/aprs/hdlc.[ch] $(RF)/core/aprs/ax25.[ch] $(T)/core/aprs/
	patch -s -p1 -d $(T) < ../patches/0001-afsk-raw-bit-hook.patch
	touch $@

# Copied, not linked: "../air/..." from a linked directory would resolve beside its real path
$(T)/core/pkt/.copied: $(wildcard ../src/pkt/*) $(T)/.linked
	rm -rf $(T)/core/pkt && mkdir -p $(T)/core/pkt && cp ../src/pkt/* $(T)/core/pkt/
	touch $@

$(B)/test_air: test_air.c $(T)/core/pkt/.copied
	$(CC) $(CFLAGS) -I$(T) -o $@ test_air.c $(T)/core/pkt/pkt_air.c $(T)/core/pkt/il2p.c \
		$(T)/core/air/air_framer.c $(T)/core/air/air_softmodem.c -lm

$(B)/test_audio: test_audio.c $(T)/core/pkt/.copied $(T)/core/aprs/.patched
	$(CC) $(CFLAGS) -I$(T) -I$(T)/core -o $@ test_audio.c $(T)/core/pkt/pkt_gfsk.c $(T)/core/pkt/pkt_qpsk.c \
		$(T)/core/pkt/pkt_il2p_rx.c $(T)/core/pkt/pkt_afsk_il2p.c $(T)/core/pkt/il2p.c $(APRS_SRC) -lm

# Corpus decoder (tools/corpus_check.py): no sanitizers, it only reads audio
$(B)/decode_raw: decode_raw.c $(T)/core/pkt/.copied $(T)/core/aprs/.patched
	$(CC) -O2 -std=c11 -Wall -Wextra -Werror -I$(T) -I$(T)/core -o $@ decode_raw.c $(T)/core/pkt/pkt_gfsk.c \
		$(T)/core/pkt/pkt_afsk_il2p.c $(APRS_SRC) \
		$(T)/core/pkt/pkt_qpsk.c $(T)/core/pkt/pkt_il2p_rx.c $(T)/core/pkt/pkt_air.c $(T)/core/pkt/il2p.c \
		$(T)/core/air/air_framer.c $(T)/core/air/air_softmodem.c

# AX.25 connected mode (src/pkt/ax25_link.c): portable, no RadioFoundry
$(B)/test_link: test_link.c ../src/pkt/ax25_link.c ../src/pkt/ax25_link.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -o $@ test_link.c ../src/pkt/ax25_link.c

# The TNC2-like terminal (src/pkt/pkt_term.c): portable
$(B)/test_term: test_term.c ../src/pkt/pkt_term.c ../src/pkt/pkt_term.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I../src/pkt -o $@ test_term.c ../src/pkt/pkt_term.c

# The link layer behind a KISS TCP server, for the LinBPQ interop (tests/link_bpq.py)
$(B)/link_kiss_peer: link_kiss_peer.c ../src/pkt/ax25_link.c ../src/pkt/ax25_link.h
	mkdir -p $(B)
	$(CC) -O2 -g -std=c11 -Wall -Wextra -Werror -I../src/pkt -o $@ link_kiss_peer.c ../src/pkt/ax25_link.c

.PHONY: interop-bpq
interop-bpq: $(B)/link_kiss_peer
	python3 link_bpq.py $(B)/link_kiss_peer

$(B)/test_mode: test_mode.c ../src/pkt/pkt_mode.c ../src/pkt/pkt_mode.h
	mkdir -p $(B)
	$(CC) $(CFLAGS) -o $@ test_mode.c ../src/pkt/pkt_mode.c

$(B)/oracle/.copied:
	mkdir -p $(B)/oracle
	cp $(MMDVM)/IL2PTX.* $(MMDVM)/IL2PRX.* $(MMDVM)/IL2PRS.* $(MMDVM)/AX25CRC.* $(MMDVM)/Hamming.* $(B)/oracle/
	cp oracle/stub/*.h oracle/mmdvm_il2p.cpp $(B)/oracle/
	touch $@

$(B)/oracle.a: $(B)/oracle/.copied
	cd $(B)/oracle && $(CXX) $(CXXFLAGS) -c IL2PTX.cpp IL2PRX.cpp IL2PRS.cpp AX25CRC.cpp Hamming.cpp mmdvm_il2p.cpp
	ar rcs $@ $(B)/oracle/*.o

$(B)/test_il2p: test_il2p.c $(PKT) ../src/pkt/il2p.h $(B)/oracle.a
	$(CC) $(CFLAGS) -c test_il2p.c -o $(B)/test_il2p.o
	$(CC) $(CFLAGS) -c ../src/pkt/il2p.c -o $(B)/il2p.o
	$(CXX) $(CXXFLAGS) $(B)/test_il2p.o $(B)/il2p.o $(B)/oracle.a -o $@

clean:
	rm -rf $(B)
