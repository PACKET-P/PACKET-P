// OFDM-FM: pdn-soundmodem's ofdm-fm-6k-fast (and the rest of its geometry-0/1 family) as 24 kHz audio, fixed
// point. Transmit: an AX.25 frame (no FCS) to int16 samples for the FM modulator. Receive: discriminator samples
// to frames, streaming (each symbol is transformed as it arrives; the burst is decoded when its last symbol is in).
//
// The waveform (docs/OFDM-FM-PORT.md): 1024-point real transform at 24 kHz (pdn: 2048 at 48 kHz, the same 23.4375
// Hz bins, so the 24 kHz signal is the 48 kHz one sampled every other point), 32-sample cyclic prefix, carriers
// from bin 9. A burst is: silent lead-in symbols, a sync symbol (even bins of geometry 0 only, so its halves
// repeat), the geometry-0 reference symbol (a fixed +-1 pattern), one header symbol (52 bits, K=9 rate 1/2 tail
// biting, interleaved, BPSK on geometry 0), the payload geometry's reference symbol (geometry 1 only), then the
// payload: frame + CRC-16/X.25, scrambled, convolutional code (K=7 rate 2/3 for 6k-fast) tail biting, punctured,
// golden-prime interleaved, Gray QAM (64 for 6k-fast) on the data carriers, pilots between.
// Geometry 0 = 116 carriers (112 data + 4 pilots, 211 Hz..2.9 kHz); geometry 1 = 248 (240 + 8, 211 Hz..6.0 kHz).
//
// Receive copes with an unknown gain, either polarity, a DC offset (blocked at the input) and a sample clock
// error (each payload symbol's timing is measured against the reference, decision directed); the channel
// estimate is denoised (pdn's delay-domain Wiener filter) and refined from the payload's own decisions.
#ifndef PKT_OFDM_H
#define PKT_OFDM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pkt_il2p_rx.h"	// pkt_frame_cb
#include "pkt_limits.h"
#include "pkt_ofdm_dsp.h"

#define PKT_OFDM_RATE		24000u
#define PKT_OFDM_N		1024u
#define PKT_OFDM_CP		32u
#define PKT_OFDM_SYM		(PKT_OFDM_N + PKT_OFDM_CP)	// samples a symbol (44 ms)
#define PKT_OFDM_FIRST		9u				// the lowest carrier's bin
#define PKT_OFDM_G0		116u				// carriers in geometry 0 (data + pilots)
#define PKT_OFDM_G1		248u				// ... geometry 1

// The longest frame carried either way (pdn's limit is 4095; a longer burst is skipped)
#ifndef PKT_OFDM_MAX_PAYLOAD
#define PKT_OFDM_MAX_PAYLOAD	PKT_AX25_MAX
#endif
// Payload symbols the receiver holds: 4 carry 478 bytes at 6k-fast (QAM-64 rate 2/3, 1440 coded bits a symbol)
#ifndef PKT_OFDM_RX_SYMS
#define PKT_OFDM_RX_SYMS	4u
#endif
#define PKT_OFDM_RX_LLR		(PKT_OFDM_RX_SYMS * 240u * 6u)	// coded bits the receiver holds
#define PKT_OFDM_RING		2048u				// receive history, samples (a power of two)
#define PKT_OFDM_TRACK		384u				// sync metric points kept while on a plateau

// A mode: payload geometry (0, 1), bits a carrier (1, 2, 4..8: BPSK, QPSK, QAM-16..256) and coding id (pdn's: 0 none,
// 1/2/3 K=7 rate 1/2, 2/3, 3/4, 4/5/6 K=9 1/2, 2/3, 3/4, 8/9 K=7 5/6, 7/8). Receive takes whatever a header names.
typedef struct {
	uint8_t geometry, bits, coding;
} pkt_ofdm_mode_t;
#define PKT_OFDM_6K_FAST	((pkt_ofdm_mode_t){1, 6, 2})	// ofdm-fm-6k-fast: QAM-64, K=7 rate 2/3
#define PKT_OFDM_6K		((pkt_ofdm_mode_t){1, 2, 1})	// ofdm-fm-6k: QPSK, rate 1/2
#define PKT_OFDM_NARROW		((pkt_ofdm_mode_t){0, 2, 1})	// ofdm-fm-narrow

// --- Transmit ---
typedef struct {
	pkt_ofdm_mode_t mode;
	ofdm_code_t code;
	int16_t amp;		// counts for pdn's full scale 1.0 (its references peak at 0.7)
	uint16_t len;		// frame bytes
	uint32_t nbits, ncoded, binv;	// info bits (frame + CRC), coded bits, the interleaver's inverse stride
	uint16_t nsym, sym;	// symbols in the burst (lead-in included), the next to render
	uint16_t lead_in, pay_from;	// lead-in symbols, the first payload symbol (after the lead-in)
	uint16_t pos;		// next sample of buf
	uint8_t hdr[7];		// the header's 52 bits
	uint8_t frame[PKT_OFDM_MAX_PAYLOAD + 2];	// frame + CRC, scrambled
	int16_t buf[PKT_OFDM_SYM];
	int32_t work[PKT_OFDM_N];
	int16_t car[2 * PKT_OFDM_G1];	// the symbol's carriers as meant (Q12), for the error bound
} pkt_ofdm_tx_t;

// False if the frame is too long or the mode unknown. lead_in silent symbols go first (pdn sends
// ceil(TXDELAY / 44 ms), at least one, before the first frame of a keyup and none between contiguous bursts).
bool pkt_ofdm_tx_start(pkt_ofdm_tx_t *t, pkt_ofdm_mode_t mode, const uint8_t *frame, size_t n, int16_t amp,
		       unsigned lead_in);
// Up to max samples; 0 when the burst is out
size_t pkt_ofdm_tx_pcm(pkt_ofdm_tx_t *t, int16_t *out, size_t max);
// Samples in the burst started last
static inline uint32_t pkt_ofdm_tx_samples(const pkt_ofdm_tx_t *t) { return (uint32_t)t->nsym * PKT_OFDM_SYM; }

// --- Receive ---
typedef struct {
	uint32_t syncs;		// sync symbols found
	uint32_t headers;	// headers read (CRC good)
	uint32_t frames;	// frames delivered
	uint32_t crc_fail;	// payloads read that failed their CRC
	uint32_t skipped;	// headers naming something this receiver cannot hold (too long, 8-PSK, LDPC, geometry 2+)
	uint32_t retries;	// frames that needed the second or third reading
	int32_t ppm;		// the last decoded burst's clock offset (theirs against ours), ppm
	int32_t snr_db;		// ... and its mean decision SNR, dB
} pkt_ofdm_stats_t;

typedef struct {
	pkt_frame_cb frame;
	void *ctx;
	pkt_ofdm_stats_t st;
	// input
	int32_t dc_x, dc_y;	// DC blocker (y x 256)
	uint32_t t;		// samples taken
	int16_t ring[PKT_OFDM_RING];
	// sync search (Schmidl-Cox on the sync symbol's repeated halves)
	uint8_t state;
	bool sums, refined;
	uint32_t scan;		// the next candidate start
	int64_t dot, ea, eb;
	uint32_t trk_from, peak_at;
	uint16_t trk_n;
	int32_t peak;
	uint16_t trk[PKT_OFDM_TRACK];	// metric^2, Q15
	// the burst
	uint32_t base;		// its sync symbol's start (the window sits PKT_OFDM_CP / 2 into the prefix)
	uint8_t sym;		// the next symbol to read: 0 sync, 1 reference, 2 header, 3 payload reference ...
	uint8_t geometry, bits, coding, pay_from;
	uint16_t len, nsym;	// frame bytes, payload symbols
	int8_t bin_sh;		// payload bins are stored >> bin_sh
	int64_t noise0, noise1;	// per-bin noise power from the sync symbol's empty bins, per geometry
	ofdm_c32 h0[PKT_OFDM_G0], h1[PKT_OFDM_G1];	// channel estimates (FFT scale)
	int16_t bins[PKT_OFDM_RX_SYMS][2 * PKT_OFDM_G1];
	int8_t llr[PKT_OFDM_RX_LLR];
	uint8_t out[PKT_OFDM_MAX_PAYLOAD + 2];
	int32_t work[PKT_OFDM_N];	// the FFT; per-carrier scratch while decoding
	ofdm_c32 hs[PKT_OFDM_G1], g[PKT_OFDM_G1];	// decoding: the channel (bin scale) and its inverse
	uint16_t wq[PKT_OFDM_G1];	// decoding: carrier weights, Q8
	int32_t delay[PKT_OFDM_RX_SYMS];	// decoding: each payload symbol's timing against the reference, Q16 samples
	int64_t soft[104];	// the header's soft bits
	ofdm_vit_t vit;
} pkt_ofdm_rx_t;

void pkt_ofdm_rx_init(pkt_ofdm_rx_t *r, pkt_frame_cb frame, void *ctx);
void pkt_ofdm_rx(pkt_ofdm_rx_t *r, const int16_t *s, size_t n);
// Channel busy by the decoder (DCD): on a sync plateau or inside a burst
static inline bool pkt_ofdm_rx_busy(const pkt_ofdm_rx_t *r) { return r->state != 0; }

#endif
