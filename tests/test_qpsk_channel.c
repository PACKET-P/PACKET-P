// QPSK 3600's receiver (src/pkt/pkt_qpsk.c) on simulated FM channels and on real captures.
//
// The channel: our modulator at 8 kHz, then a real FM link at 48 kHz complex baseband: the transmitter's audio path,
// frequency modulation (2.5 kHz peak deviation), white noise at a carrier-to-noise ratio measured in the receiver's
// 8 kHz IF bandwidth (pdn-soundmodem's FM axis), the IF filter, a discriminator, the receiver's audio path, and back
// to 8 kHz. Between bursts the carrier is off, so the receiver hears the discriminator's full noise.
//   fm-data  flat audio both ends (a data port, or patch 0066's flat receive)
//   fm-mic   mic to speaker: 750 us pre-emphasis, then a 300 Hz - 2.8 kHz band-pass (fourth-order Butterworth high
//            and low pass) on transmit; the same band-pass and 750 us de-emphasis on receive. The band-pass's edge
//            is the one fitted to the HR_C7000 capture (tests/qpsk/cap_bad.s16: two radios' audio paths measured
//            end to end, -3.5 dB at 2.6 kHz, -8 at 3 kHz); its phase reproduces the capture's bit error noise free
//   fm-meas  a flat FM link, then the end-to-end audio response measured from that capture
//            (tests/qpsk/cap_bad_fir.h) as the receiver's audio path
//
//   test_qpsk_channel                quick checks (make test): the captures and a few channel points
//   test_qpsk_channel sweep [N] [WAVDIR]   frames decoded against CNR, each channel, N frames a point (default 50);
//                                    WAVDIR: also write each point's audio as an 8 kHz WAV (for pdn-soundmodem)
//   test_qpsk_channel decode FILE.s16 ...  frames in 8 kHz recordings
//   test_qpsk_channel keyup [NK] [WAVDIR|-] [PDN.f32|-] [SOURCE]  key-ups of 4 frames (300 ms, then a short
//                                    preamble): frame 1 and frames 2-4 decoded (docs/QPSK-RECEIVER.md)
//   test_qpsk_channel keyframes [NK]   the key-up bench's frames, for tools/pdn_keyup
// Diagnostics: ber [CNR [PRE_MS]] (raw bit errors along long bursts; build with -DPKT_QPSK_TAP), mini [N] (a few points;
// MINI2=1: the knee points the design was tuned on), point CH CNR N [SEED] (BDBG=1: burst by burst), cal HP HPO LP LPO
// (the captured frame through a band-pass shape, noise free)
#define _DEFAULT_SOURCE	// M_PI
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pkt_il2p_rx.h"
#include "pkt_qpsk.h"

#include "qpsk/cap_bad_fir.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void)
{
	rs ^= rs << 13;
	rs ^= rs >> 7;
	rs ^= rs << 17;
	return (uint32_t)(rs >> 16);
}
static double gauss(void)
{
	double u = (rnd() + 1.0) / 4294967297.0, v = (rnd() + 1.0) / 4294967297.0;
	return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

// --- Filters ---
typedef struct {
	double b0, b1, b2, a1, a2, z1, z2;
} biquad_t;

static double bq(biquad_t *f, double x)
{
	double y = f->b0 * x + f->z1;
	f->z1 = f->b1 * x - f->a1 * y + f->z2;
	f->z2 = f->b2 * x - f->a2 * y;
	return y;
}

// RBJ's low or high pass at f0, quality q
static biquad_t bq_pass(double fs, double f0, double q, bool high)
{
	double w = 2 * M_PI * f0 / fs, c = cos(w), al = sin(w) / (2 * q), a0 = 1 + al;
	biquad_t f = {0};
	if (high) {
		f.b0 = (1 + c) / 2 / a0;
		f.b1 = -(1 + c) / a0;
	} else {
		f.b0 = (1 - c) / 2 / a0;
		f.b1 = (1 - c) / a0;
	}
	f.b2 = f.b0;
	f.a1 = -2 * c / a0;
	f.a2 = (1 - al) / a0;
	return f;
}

// First order (1 + s tz) / (1 + s tp) by the bilinear transform (tz 0: a pole alone)
static biquad_t bq_first(double fs, double tz, double tp)
{
	double k = 2 * fs, a0 = 1 + k * tp;
	biquad_t f = {0};
	f.b0 = (1 + k * tz) / a0;
	f.b1 = (1 - k * tz) / a0;
	f.a1 = (1 - k * tp) / a0;
	return f;
}

#define MAXBQ 16
typedef struct {
	biquad_t s[MAXBQ];
	int n;
} chain_t;

static void chain_add(chain_t *c, biquad_t f)
{
	c->s[c->n++] = f;
}

// Butterworth as biquads (and a first-order section for an odd order)
static void chain_butter(chain_t *c, double fs, double f0, int order, bool high)
{
	for (int k = 1; k <= order / 2; k++) {
		chain_add(c, bq_pass(fs, f0, 1 / (2 * sin((2 * k - 1) * M_PI / (2 * order))), high));
	}
	if (order & 1) {
		double t = 1 / (2 * fs * tan(M_PI * f0 / fs));	// 1 / the prewarped corner
		biquad_t f = bq_first(fs, high ? t : 0, t);
		if (high) {	// s t / (1 + s t): the zero's 1 + s t less the 1
			double k = 2 * fs, a0 = 1 + k * t;
			f.b0 = k * t / a0;
			f.b1 = -k * t / a0;
		}
		chain_add(c, f);
	}
}

static double chain(chain_t *c, double x)
{
	for (int i = 0; i < c->n; i++) {
		x = bq(&c->s[i], x);
	}
	return x;
}

// Windowed-sinc low pass, `n` taps (odd), cutoff fc of fs (Blackman)
static void fir_lp(double *h, int n, double fc, double fs)
{
	double sum = 0;
	for (int i = 0; i < n; i++) {
		double m = i - (n - 1) / 2.0, x = 2 * fc / fs;
		double s = m == 0 ? x : sin(M_PI * x * m) / (M_PI * m);
		double w = 0.42 - 0.5 * cos(2 * M_PI * i / (n - 1)) + 0.08 * cos(4 * M_PI * i / (n - 1));
		h[i] = s * w;
		sum += h[i];
	}
	for (int i = 0; i < n; i++) {
		h[i] /= sum;
	}
}

// --- The channel ---
enum { CH_DATA, CH_MIC, CH_MEAS, CH_N };
static const char *const ch_name[CH_N] = {"fm-data", "fm-mic", "fm-meas"};

typedef struct {
	int kind;
	double cnr_db;		// INFINITY: no noise
	double shift_hz;	// the audio carrier moved (an off-frequency modem): +-20, +-50 Hz
	double gain;		// the receiver's audio level, 1: 2.5 kHz deviation to 8000 counts
	int tx_voice, rx_voice;	// -1: as the kind says; 0 flat, 1 band-pass and pre/de-emphasis, 2 band-pass alone
} chan_t;

#define UP	6	// 48 kHz
#define IF_N	127
#define DEC_N	241
#define INTP_N	(UP * 40 + 1)
#define DEV_HZ	2500.0

static double h_if[IF_N], h_dec[DEC_N], h_int[INTP_N];
static void chan_init(void)
{
	static bool done;
	if (done) {
		return;
	}
	done = true;
	fir_lp(h_if, IF_N, 4000, 48000);	// 8 kHz IF (12.5 kHz channel)
	fir_lp(h_dec, DEC_N, 3800, 48000);
	fir_lp(h_int, INTP_N, 3800, 48000);
	for (int i = 0; i < INTP_N; i++) {
		h_int[i] *= UP;
	}
}

// The voice band-pass (both ends): Butterworth high and low pass
static double vb_hp = 400, vb_lp = 3200;
static int vb_hpo = 8, vb_lpo = 2;

static void voice_tx(chain_t *c, bool pre)
{
	if (pre) {
		chain_add(c, bq_first(48000, 750e-6, 1 / (2 * M_PI * 10000)));	// zero at 212 Hz, pole at 10 kHz
	}
	chain_butter(c, 48000, vb_hp, vb_hpo, true);
	chain_butter(c, 48000, vb_lp, vb_lpo, false);
}

static void voice_rx(chain_t *c, bool de)
{
	chain_butter(c, 48000, vb_hp, vb_hpo, true);
	chain_butter(c, 48000, vb_lp, vb_lpo, false);
	if (de) {
		biquad_t f = bq_first(48000, 0, 750e-6);
		double g = hypot(1, 2 * M_PI * 1000 * 750e-6);	// unity at 1 kHz
		f.b0 *= g;
		f.b1 *= g;
		chain_add(c, f);
	}
}

// Hilbert-transform frequency shift of 8 kHz audio
static void shift_audio(double *x, size_t n, double hz)
{
	enum { HN = 101 };
	static double y[1 << 20];
	double h[HN];
	for (int i = 0; i < HN; i++) {
		int m = i - HN / 2;
		double w = 0.42 - 0.5 * cos(2 * M_PI * i / (HN - 1)) + 0.08 * cos(4 * M_PI * i / (HN - 1));
		h[i] = (m & 1) ? 2 / (M_PI * m) * w : 0;
	}
	for (size_t i = 0; i < n; i++) {
		double q = 0;
		for (int k = 0; k < HN; k++) {
			long j = (long)i + HN / 2 - k;
			if (j >= 0 && j < (long)n) {
				q += h[k] * x[j];
			}
		}
		double p = 2 * M_PI * hz * (double)i / 8000;
		y[i] = x[i] * cos(p) - q * sin(p);
	}
	memcpy(x, y, n * sizeof(double));
}

// One burst's audio x (8 kHz, carrier `lead` samples either side of it) through the channel, then `gap` samples of no
// carrier; appended to out (int16), returns the new length
static size_t channel(const chan_t *c, const double *x, size_t nx, int16_t *out, size_t at, size_t max, size_t gap)
{
	chan_init();
	bool tv = c->tx_voice >= 0 ? c->tx_voice != 0 : c->kind == CH_MIC;
	bool rv = c->rx_voice >= 0 ? c->rx_voice != 0 : c->kind == CH_MIC;
	static double a[1 << 20];
	size_t n = nx;
	memcpy(a, x, n * sizeof(double));
	if (c->shift_hz != 0) {
		shift_audio(a, n, c->shift_hz);
	}
	// Up to 48 kHz and through the transmitter's audio path; the peak sets the deviation
	static double u[6 << 20];
	size_t nu = n * UP;
	chain_t txc = {.n = 0};
	if (tv) {
		voice_tx(&txc, c->tx_voice < 0 ? c->kind == CH_MIC : c->tx_voice == 1);
	}
	double pk = 1e-9;
	for (size_t i = 0; i < nu; i++) {
		double v = 0;
		// x upsampled with zeros between, interpolated: tap k meets input (i + INTP_N/2 - k) / UP when whole
		for (int k = (int)((i + INTP_N / 2) % UP); k < INTP_N; k += UP) {
			long j = ((long)i + INTP_N / 2 - k) / UP;
			if (j >= 0 && j < (long)n) {
				v += h_int[k] * a[j];
			}
		}
		u[i] = chain(&txc, v);
		pk = fabs(u[i]) > pk ? fabs(u[i]) : pk;
	}
	// FM, noise, IF filter, discriminator; then the gap with the carrier off
	double nsig = isinf(c->cnr_db) ? 0 : sqrt(6.0 / pow(10, c->cnr_db / 10) / 2);	// per component, 48k of 8k
	size_t ng = gap * UP, total = nu + ng;
	static double zr[IF_N], zi[IF_N];
	static double dq[DEC_N];
	memset(zr, 0, sizeof(zr));
	memset(zi, 0, sizeof(zi));
	memset(dq, 0, sizeof(dq));
	chain_t rxc = {.n = 0};
	if (rv) {
		voice_rx(&rxc, c->rx_voice < 0 ? c->kind == CH_MIC : c->rx_voice == 1);
	}
	double ph = 0, pr = 1, pi = 0;
	int zp = 0, dp = 0;
	size_t at0 = at;
	static double m[1 << 20];
	for (size_t i = 0; i < total; i++) {
		double sr = 0, si = 0;
		if (i < nu) {
			ph += 2 * M_PI * DEV_HZ * u[i] / pk / 48000;
			if (ph > M_PI) {
				ph -= 2 * M_PI;
			} else if (ph < -M_PI) {
				ph += 2 * M_PI;
			}
			sr = cos(ph);
			si = sin(ph);
		}
		zr[zp] = sr + nsig * gauss();
		zi[zp] = si + nsig * gauss();
		double fr = 0, fi = 0;
		for (int k = 0; k < IF_N; k++) {
			int j = (zp - k + IF_N) % IF_N;
			fr += h_if[k] * zr[j];
			fi += h_if[k] * zi[j];
		}
		zp = (zp + 1) % IF_N;
		double dr = fr * pr + fi * pi, di = fi * pr - fr * pi;
		pr = fr;
		pi = fi;
		double hz = atan2(di, dr) * 48000 / (2 * M_PI);
		dq[dp] = chain(&rxc, hz);
		dp = (dp + 1) % DEC_N;
		if (i % UP == 0 && at < max) {
			double v = 0;
			for (int k = 0; k < DEC_N; k++) {
				v += h_dec[k] * dq[(dp - 1 - k + 2 * DEC_N) % DEC_N];
			}
			v = v / DEV_HZ * 8000 * c->gain;
			m[at - at0] = v;
			out[at++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
		}
	}
	if (c->kind == CH_MEAS) {	// the measured response as the receiver's audio path
		for (size_t i = 0; i < at - at0; i++) {
			double v = 0;
			for (int k = 0; k < CAP_BAD_FIR_N; k++) {
				long j = (long)i + CAP_BAD_FIR_N / 2 - k;
				if (j >= 0 && j < (long)(at - at0)) {
					v += cap_bad_fir[k] * m[j];
				}
			}
			out[at0 + i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
		}
	}
	return at;
}

// --- Frames, bursts ---
static void call(uint8_t *f, const char *c, int ssid, bool last, bool cmd)
{
	for (int i = 0; i < 6; i++) {
		f[i] = (uint8_t)((*c ? *c++ : ' ') << 1);
	}
	f[6] = (uint8_t)(0x60 | (ssid << 1) | (last ? 1 : 0) | (cmd ? 0x80 : 0));
}

static size_t aprs_frame(uint8_t *f, size_t info)
{
	call(f, "APDR16", 0, false, true);
	call(f + 7, "M0ABC", 9, false, false);
	call(f + 14, "WIDE1", 1, false, false);
	call(f + 21, "WIDE2", 1, true, false);
	size_t n = 28;
	f[n++] = 0x03;
	f[n++] = 0xF0;
	for (size_t i = 0; i < info; i++) {
		f[n++] = (uint8_t)(' ' + rnd() % 95);
	}
	return n;
}

#define MAXF 256
static uint8_t fdat[MAXF][PKT_AX25_MAX];
static size_t flen[MAXF];
static bool fgot[MAXF];
static unsigned nf, ngood, nother;

static void on_frame(const uint8_t *ax25, size_t n, void *ctx)
{
	(void)ctx;
	for (unsigned i = 0; i < nf; i++) {
		if (flen[i] == n && memcmp(fdat[i], ax25, n) == 0) {
			if (!fgot[i]) {
				fgot[i] = true;
				ngood++;
			}
			return;
		}
	}
	nother++;
}

// The audio of one burst at 8 kHz: `lead` samples of quiet carrier, preamble, the frame(s), quiet carrier
static size_t burst_audio(const uint8_t *bytes, size_t nb, double *x, size_t lead)
{
	static int16_t pcm[1 << 18];
	pkt_qpsk_tx_t t;
	pkt_qpsk_tx_start(&t, bytes, nb, 12000);
	size_t n = 0, k;
	while ((k = pkt_qpsk_tx_pcm(&t, pcm + n, 256)) != 0) {
		n += k;
	}
	size_t m = 0;
	for (size_t i = 0; i < lead; i++) {
		x[m++] = 0;
	}
	for (size_t i = 0; i < n; i++) {
		x[m++] = pcm[i];
	}
	for (size_t i = 0; i < lead; i++) {
		x[m++] = 0;
	}
	return m;
}

static double pre_ang;
static int16_t audio[4 << 20];
static size_t bend[MAXF];
static size_t naudio;

static unsigned run_rx(const int16_t *s, size_t n, pkt_qpsk_rx_t *r)
{
	pkt_qpsk_rx_init(r, on_frame, NULL);
	for (size_t at = 0; at < n; at += 160) {
		pkt_qpsk_rx(r, s + at, n - at < 160 ? n - at : 160);
	}
	return ngood;
}

// N random APRS frames, one a burst, `pre_ms` of preamble, through the channel; returns frames decoded
static unsigned point(const chan_t *c, unsigned n, unsigned pre_ms, uint64_t seed, const char *wavpath)
{
	static uint8_t bytes[2048];
	static double x[1 << 18];
	static pkt_qpsk_rx_t r;
	rs = seed;
	nf = n;
	ngood = nother = 0;
	naudio = 0;
	memset(fgot, 0, sizeof(fgot));
	for (unsigned i = 0; i < n; i++) {
		flen[i] = aprs_frame(fdat[i], 10 + rnd() % 190);
		const uint8_t *fp[1] = {fdat[i]};
		size_t nb = pkt_il2p_burst(fp, &flen[i], 1, PKT_QPSK_PREAMBLE, pre_ms * 3600u / 8000u, 4, bytes,
					   sizeof(bytes));
		size_t nx = burst_audio(bytes, nb, x, 800);
		naudio = channel(c, x, nx, audio, naudio, sizeof(audio) / 2, 2000 + rnd() % 400);
		bend[i] = naudio;
	}
	if (wavpath != NULL) {
		FILE *f = fopen(wavpath, "wb");
		if (f != NULL) {
			uint32_t d = (uint32_t)naudio * 2, rr = 36 + d, rate = 8000, br = 16000, fmt = 16;
			uint16_t one = 1, ba = 2, bits = 16;
			fwrite("RIFF", 1, 4, f); fwrite(&rr, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
			fwrite(&one, 2, 1, f); fwrite(&one, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&br, 4, 1, f);
			fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f);
			fwrite(audio, 2, naudio, f);
			fclose(f);
		}
	}
	unsigned got;
	if (getenv("BDBG")) {
		// burst by burst: the deframer's counters after each
		pkt_qpsk_rx_init(&r, on_frame, NULL);
		size_t at = 0;
		for (unsigned i = 0; i < n; i++) {
			unsigned s0 = r.il2p.syncs, h0 = r.il2p.bad_headers, f0 = r.il2p.frames, b0 = r.il2p.bad_frames;
			size_t end = bend[i];
			while (at < end) {
				size_t k = end - at < 160 ? end - at : 160;
				pkt_qpsk_rx(&r, audio + at, k);
				at += k;
			}
			double ce = 0, en = 1;
#ifdef PKT_QPSK_EQ_TAPS
			for (int j = 0; j < PKT_QPSK_EQ_TAPS; j++) {
				double e2 = (double)r.wr[j] * r.wr[j] + (double)r.wi[j] * r.wi[j];
				ce += j * e2;
				en += e2;
			}
#endif
			printf("  burst %u (%zu bytes): sync+hdr %u bad hdr %u frames %u bad %u | cen %.2f pre angle %.0f\n", i,
			       flen[i], r.il2p.syncs - s0, r.il2p.bad_headers - h0, r.il2p.frames - f0, r.il2p.bad_frames - b0,
			       ce / en, pre_ang);
		}
		got = ngood;
	} else {
		got = run_rx(audio, naudio, &r);
	}
	if (getenv("GOT")) {
		for (unsigned i = 0; i < n; i++) {
			if (fgot[i]) {
				printf("%u\n", i);
			}
		}
	}
	if (getenv("PDBG")) {
		printf("[syncs %u bad hdr %u bad frames %u frames %u other %u] ", r.il2p.syncs, r.il2p.bad_headers,
		       r.il2p.bad_frames, r.il2p.frames, nother);
	}
	return got;
}

// The frame radio 2 lost on air (tests/qpsk/cap_bad.s16): a 19-byte IL2P+CRC frame, header only. Its encoded bytes,
// from a clean copy of the same transmission (SDR, de-emphasized)
static const uint8_t cap_frame[19] = {0xAB, 0xFA, 0x79, 0x85, 0xF1, 0x8C, 0x15, 0x78, 0x2E, 0x8C, 0xA5, 0x31, 0xD5,
				      0x2B, 0x75, 0x5A, 0x7F, 0x71, 0x2B};

// The captured frame through a channel with no noise: the RS fixes it needed (-1: lost)
static int cap_frame_fixes(const chan_t *c, unsigned pre_ms)
{
	static uint8_t bytes[256];
	static double x[1 << 16];
	static pkt_qpsk_rx_t r;
	size_t nb = 0, pre = pre_ms * 3600u / 8000u;
	memset(bytes, 0, pre);
	nb = pre;
	bytes[nb++] = 0xF1;
	bytes[nb++] = 0x5E;
	bytes[nb++] = 0x48;
	memcpy(bytes + nb, cap_frame, sizeof(cap_frame));
	nb += sizeof(cap_frame);
	memset(bytes + nb, 0, 4);
	nb += 4;
	size_t nx = burst_audio(bytes, nb, x, 800);
	naudio = channel(c, x, nx, audio, 0, sizeof(audio) / 2, 800);
	nf = 0;
	ngood = nother = 0;
	if (getenv("DUMP")) { FILE *df = fopen(getenv("DUMP"), "ab"); fwrite(audio, 2, naudio, df); fclose(df); }
	run_rx(audio, naudio, &r);
	return r.il2p.frames == 1 && nother == 1 ? (int)r.il2p.fixed : -1;
}

// Raw bit errors: a long burst of known random bytes after the sync, through the channel; the receiver's dibits
// (pkt_qpsk_tap) aligned on the sync. Prints errors per 100 symbols of payload
static uint8_t tap_bits[1 << 16];
static size_t ntap;
void pkt_qpsk_tap(const pkt_qpsk_rx_t *r, unsigned dibit, int32_t i, int32_t q)
{
	static double aerr, amag;
	static unsigned an;
#ifdef PKT_QPSK_EQ_TAPS
	if (r->rev >= 60 && r->dcd) {
		pre_ang = 0.9 * pre_ang + 0.1 * (fmod(atan2(q, i) * 180 / M_PI + 360 + 45, 90) - 45);
	}
#endif
#ifdef PKT_QPSK_EQ_TAPS
	if (getenv("TRACE")) {
		double a = atan2(q, i) * 180 / M_PI, m = hypot(i, q);
		a = fmod(a + 360 + 45, 90) - 45;
		aerr += fabs(a);
		amag += m;
		an++;
		if (getenv("TRACE1") && r->syms >= (unsigned)atoi(getenv("TRACE1")) && r->syms < (unsigned)atoi(getenv("TRACE1")) + 100) {
			printf("(%u t%+lld a%.0f m%.0f dcd %d ad %u rev %u w2 %.2f)\n", r->syms,
			       (long long)(r->t - 160 - 40 * (int64_t)r->syms), a, m, r->dcd_c, r->adapted, r->rev,
			       r->wr[PKT_QPSK_EQ_CENTER] / 1048576.0);
		}
		if (r->syms % 25 == 0 && !getenv("TRACE1")) {
			double ce = 0, en = 0;
			for (int j = 0; j < PKT_QPSK_EQ_TAPS; j++) {
				double e2 = (double)r->wr[j] * r->wr[j] + (double)r->wi[j] * r->wi[j];
				ce += j * e2;
				en += e2;
			}
			printf("[%u t%+lld dcd %d busy %d |ae| %.1f mag %.0f cen %.2f w%d %.2f fr %d]\n", r->syms,
			       (long long)(r->t - 160 - 40 * (int64_t)r->syms), r->dcd_c, r->il2p.state, aerr / an,
			       amag / an, ce / en, PKT_QPSK_EQ_CENTER, r->wr[PKT_QPSK_EQ_CENTER] / 1048576.0, r->fr);
			aerr = amag = 0;
			an = 0;
		}
	}
#else
	(void)r; (void)i; (void)q; (void)aerr; (void)amag; (void)an;
#endif
	if (ntap + 2 <= sizeof(tap_bits)) {
		tap_bits[ntap++] = (uint8_t)(dibit >> 1);
		tap_bits[ntap++] = (uint8_t)(dibit & 1u);
	}
}

static void ber(const chan_t *c, unsigned pre_ms, unsigned info, unsigned bursts)
{
	unsigned nbytes = info;
	static uint8_t bytes[4096];
	static double x[1 << 18];
	static pkt_qpsk_rx_t r;
	unsigned blk[64] = {0}, tot = 0, lost = 0;
	unsigned nblk = nbytes * 4 / 100;
	for (unsigned b = 0; b < bursts; b++) {
		// A real frame, so the deframer reads it as the radio would (and the timing loop runs slow): its IL2P bytes
		static uint8_t f[PKT_AX25_MAX];
		size_t fl = aprs_frame(f, info), pre = pre_ms * 3600u / 8000u;
		const uint8_t *fp[1] = {f};
		size_t nb = pkt_il2p_burst(fp, &fl, 1, PKT_QPSK_PREAMBLE, pre, 4, bytes, sizeof(bytes));
		nbytes = (unsigned)(nb - pre - 3 - 4);
		nblk = nbytes * 4 / 100;
		size_t nx = burst_audio(bytes, nb, x, 800);
		naudio = channel(c, x, nx, audio, 0, sizeof(audio) / 2, 800);
		ntap = 0;
		run_rx(audio, naudio, &r);
		// The sync: the 24 bits with the fewest errors, either sense
		size_t best = 0;
		int be = 99;
		for (size_t k = 0; k + 24 + nbytes * 8 <= ntap; k++) {
			int e = 0;
			for (int j = 0; j < 24; j++) {
				e += tap_bits[k + j] != ((0xF15E48u >> (23 - j)) & 1u);
			}
			if (e < be) {
				be = e;
				best = k;
			}
		}
		if (be > 3 || (getenv("SLIP") && be > 1)) {
			if (getenv("SLIP")) {	// the best alignment near where the sync should be, and its errors through the header
				size_t b2 = 0;
				int e2 = 99;
				for (size_t k = 760; k < 800; k++) {
					int e = 0;
					for (int j = 0; j < 24; j++) {
						e += tap_bits[k + j] != ((0xF15E48u >> (23 - j)) & 1u);
					}
					if (e < e2) {
						e2 = e;
						b2 = k;
					}
				}
				const uint8_t *pl = bytes + pre + 3;
				unsigned eh = 0;
				for (unsigned i = 0; i < 120; i++) {
					eh += tap_bits[b2 + 24 + i] != ((pl[i >> 3] >> (7 - (i & 7))) & 1u);
				}
				printf("burst %u: sync errors %d at %zu, header bit errors %u\n", b, e2, b2, eh);
			}
			if (be > 3) {
				lost++;
				continue;
			}
		}
		const uint8_t *pl = bytes + pre + 3;
		if (getenv("SLIP") && b == 0) {
			for (unsigned blk0 = 0; blk0 < nbytes * 8; blk0 += 200) {
				printf("blk %u:", blk0 / 200);
				for (int off = -4; off <= 4; off += 2) {
					unsigned e = 0;
					for (unsigned i = blk0; i < blk0 + 200; i++) {
						unsigned want = (pl[i >> 3] >> (7 - (i & 7))) & 1u;
						e += tap_bits[best + 24 + i + off] != want;
					}
					printf(" %+d:%u", off / 2, e);
				}
				printf("\n");
			}
		}
		if (getenv("SLIP")) {
			unsigned e = 0, first = 0;
			for (unsigned i = 0; i < nbytes * 8; i++) {
				unsigned want = (pl[i >> 3] >> (7 - (i & 7))) & 1u;
				if (tap_bits[best + 24 + i] != want && e++ == 0) {
					first = i;
				}
			}
			printf("burst %u: sync at %zu (err %d), %u errors, first at bit %u, ntap %zu\n", b, best, be, e, first, ntap);
		}
		for (unsigned i = 0; i < nbytes * 8; i++) {
			unsigned want = (pl[i >> 3] >> (7 - (i & 7))) & 1u;
			if (tap_bits[best + 24 + i] != want) {
				tot++;
				if (i / 200 < 64) {
					blk[i / 200]++;
				}
			}
		}
	}
	printf("  %-8s CNR %4.0f shift %3.0f: BER %.2e (%u bursts, %u no sync) per 100 symbols:", ch_name[c->kind],
	       c->cnr_db, c->shift_hz, tot / (double)(bursts * nbytes * 8), bursts, lost);
	for (unsigned i = 0; i < nblk && i < 64; i++) {
		printf(" %u", blk[i]);
	}
	printf("\n");
}

static int16_t *load(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	int16_t *s = malloc((size_t)sz + 2);
	*n = fread(s, 2, (size_t)sz / 2, f);
	fclose(f);
	return s;
}

// Frames decoded from a recording, and the IL2P counters
static unsigned decode_file(const char *path, bool quiet)
{
	static pkt_qpsk_rx_t r;
	size_t n;
	int16_t *s = load(path, &n);
	if (s == NULL) {
		printf("  %s: cannot read\n", path);
		return 0;
	}
	nf = 0;
	ngood = nother = 0;
	run_rx(s, n, &r);
	if (!quiet) {
		printf("  %-28s %u frames (syncs %u, bad headers %u, bad frames %u, RS fixes %u)\n",
		       strrchr(path, '/') ? strrchr(path, '/') + 1 : path, nother, r.il2p.syncs, r.il2p.bad_headers,
		       r.il2p.bad_frames, r.il2p.fixed);
	}
	free(s);
	return nother;
}

#ifndef CAPS
#define CAPS "qpsk"
#endif

static void quick(void)
{
	printf("QPSK 3600 receiver on FM channels and captures:\n");
	// Radio 2 with the HR_C7000's voice band-pass on: two bursts, the second's header lost to two errors on air
	unsigned k = decode_file(CAPS "/cap_bad.s16", false);
	CHECK(k >= 1, "cap_bad: %u frames", k);
	// Radio 1's bursts off an SDR, de-emphasized and raw (discriminator)
	static const char *const pre[] = {"de", "raw"};
	for (int p = 0; p < 2; p++) {
		unsigned got = 0;
		char path[256];
		for (int i = 0; i < 15; i++) {
			snprintf(path, sizeof(path), CAPS "/%s_q%02d_qpsk.s16", pre[p], i);
			got += decode_file(path, true);
		}
		printf("  SDR %-3s copies of radio 1: %u of 15\n", pre[p], got);
		CHECK(got == 15, "SDR %s: %u of 15", pre[p], got);
	}
	// The captured frame noise free: the measured response and the model both make the error the radio saw
	for (int ch = 0; ch < CH_N; ch++) {
		chan_t c = {ch, INFINITY, 0, 1, -1, -1};
		printf("  cap_bad's frame noise free, %-8s RS fixes %d\n", ch_name[ch], cap_frame_fixes(&c, 100));
	}
	for (int ch = 0; ch < CH_N; ch++) {
		chan_t c = {ch, 20, 0, 1, -1, -1};
		unsigned got = point(&c, 10, 100, 1000u + (unsigned)ch, NULL);
		printf("  %-8s CNR 20 dB: %2u of 10\n", ch_name[ch], got);
		CHECK(got == 10, "%s at 20 dB: %u of 10", ch_name[ch], got);
	}
}

static void sweep(unsigned n, const char *wavdir)
{
	static const double cnr[] = {5, 6, 7, 8, 9, 10, 11, 12, 14, 16, 20, INFINITY};
	enum { NC = sizeof(cnr) / sizeof(cnr[0]) };
	char path[512];
	printf("Frames decoded of %u (APRS frames of 40-230 bytes, 100 ms preamble, one a burst):\n", n);
	printf("  CNR dB ");
	for (int ch = 0; ch < CH_N; ch++) {
		printf(" %8s", ch_name[ch]);
	}
	printf("\n");
	for (int i = 0; i < NC; i++) {
		printf("  %6.0f ", cnr[i]);
		for (int ch = 0; ch < CH_N; ch++) {
			chan_t c = {ch, cnr[i], 0, 1, -1, -1};
			if (wavdir != NULL) {
				snprintf(path, sizeof(path), "%s/%s_%s.wav", wavdir, ch_name[ch], isinf(cnr[i]) ? "clean" :
					 (snprintf(path + 400, 16, "%02.0f", cnr[i]), path + 400));
			}
			printf(" %8u", point(&c, n, 100, 7000u + (uint64_t)i * 31u + (uint64_t)ch, wavdir ? path : NULL));
			fflush(stdout);
		}
		printf("\n");
	}
	// Off-frequency audio carriers, levels, one end's voice path alone, a short preamble: at 12 dB
	static const struct {
		const char *what;
		chan_t c;
		unsigned pre;
	} v[] = {
		{"shift -50 Hz", {CH_DATA, 12, -50, 1, -1, -1}, 100},
		{"shift -20 Hz", {CH_DATA, 12, -20, 1, -1, -1}, 100},
		{"shift +20 Hz", {CH_DATA, 12, 20, 1, -1, -1}, 100},
		{"shift +50 Hz", {CH_DATA, 12, 50, 1, -1, -1}, 100},
		{"level x0.03", {CH_DATA, 12, 0, 0.03, -1, -1}, 100},
		{"level x3 (clips)", {CH_DATA, 12, 0, 3, -1, -1}, 100},
		{"preamble 30 ms", {CH_DATA, 12, 0, 1, -1, -1}, 30},
		{"TX voice (pre), RX flat", {CH_DATA, 12, 0, 1, 1, 0}, 100},
		{"TX flat, RX voice (de)", {CH_DATA, 12, 0, 1, 0, 1}, 100},
	};
	printf("At CNR 12 dB, of %u:            fm-data   fm-mic\n", n);
	for (size_t i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
		printf("  %-28s", v[i].what);
		for (int ch = 0; ch < 2; ch++) {
			chan_t c = v[i].c;
			if (ch == CH_MIC) {
				if (c.tx_voice >= 0) {	// one end's path: shown once
					printf("        -");
					continue;
				}
				c.kind = CH_MIC;
			}
			if (wavdir != NULL) {
				snprintf(path, sizeof(path), "%s/v%02zu_%s.wav", wavdir, i, ch_name[ch]);
			}
			printf(" %8u", point(&c, n, v[i].pre, 9000u + i * 7u + (uint64_t)ch, wavdir ? path : NULL));
			fflush(stdout);
		}
		printf("\n");
	}
}

// --- Several frames in one key-up ---
// A key-up of KF frames: frame 1 after TXDELAY (300 ms), the rest after a short preamble with the carrier up. Sources:
//   cont    our modulator, one continuous stream: 300 ms of preamble, frame 1, then 30 ms of preamble before each
//           further frame (pkt_il2p_burst with a 30 ms gap)
//   pdnsim  pdn-soundmodem's way, with our modulator: each frame modulated alone (its own carrier and phase from
//           zero, its pulse tails cut) after 300 ms or 30 ms of preamble, the pieces butted together
//   ours    our transmitter as aprs_ax25.c take_il2p builds it: 300 ms of preamble, the frames 4 bytes apart
//   pdn     pdn-soundmodem's own audio (tools/pdn_keyup: QpskModem.Modulate per frame, 300 ms then 30 ms,
//           concatenated, 12 kHz), read from a file the frames were rendered into (`keyframes` writes them)
#define KF	4
enum { KU_CONT, KU_PDNSIM, KU_OURS, KU_PDN, KU_N };
static const char *const ku_name[KU_N] = {"cont", "pdnsim", "ours", "pdn"};
static float *pdn_audio;	// key-ups: int32 count then that many floats at 12 kHz
static size_t pdn_len, pdn_at;

// Key-up k's frames: APRS frames whose text starts with their key-up and place (K07F3), for pdn's decoder's output
static void keyup_frames(unsigned nk, uint64_t seed)
{
	rs = seed;
	nf = nk * KF;
	for (unsigned i = 0; i < nf; i++) {
		flen[i] = aprs_frame(fdat[i], 10 + rnd() % 190);
		char tag[8];
		snprintf(tag, sizeof(tag), "K%02uF%u", i / KF % 100, i % KF + 1);
		memcpy(fdat[i] + 30, tag, 5);
	}
}

// 12 kHz to 8 kHz (windowed sinc, 3.8 kHz)
static size_t resample_12k(const float *in, size_t n, double *out)
{
	size_t m = n * 2 / 3;
	for (size_t j = 0; j < m; j++) {
		double t = j * 1.5, v = 0;
		long c = (long)t;
		for (long k = c - 48; k <= c + 48; k++) {
			if (k < 0 || k >= (long)n) {
				continue;
			}
			double d = t - k, x = 2 * 3800.0 / 12000 * d;
			double s = d == 0 ? 2 * 3800.0 / 12000 : sin(M_PI * x) / (M_PI * d);
			double w = 0.42 + 0.5 * cos(M_PI * d / 49) + 0.08 * cos(2 * M_PI * d / 49);
			v += in[k] * s * w;
		}
		out[j] = v * 15000;
	}
	return m;
}

// Key-up k's audio at 8 kHz, `lead` samples of quiet carrier either side
static size_t keyup_audio(int src, unsigned k, double *x, size_t lead)
{
	static uint8_t bytes[8192];
	static int16_t pcm[1 << 18];
	const uint8_t *fp[KF];
	for (unsigned j = 0; j < KF; j++) {
		fp[j] = fdat[k * KF + j];
	}
	size_t m = 0;
	for (size_t i = 0; i < lead; i++) {
		x[m++] = 0;
	}
	if (src == KU_PDN) {
		if (pdn_audio == NULL || pdn_at + 1 > pdn_len) {
			return 0;
		}
		int32_t cnt;
		memcpy(&cnt, &pdn_audio[pdn_at], 4);
		m += resample_12k(pdn_audio + pdn_at + 1, (size_t)cnt, x + m);
		pdn_at += 1 + (size_t)cnt;
	} else if (src == KU_PDNSIM) {
		for (unsigned j = 0; j < KF; j++) {
			size_t nb = pkt_il2p_burst(fp + j, &flen[k * KF + j], 1, PKT_QPSK_PREAMBLE, (j ? 30u : 300u) * 3600u / 8000u,
						   0, bytes, sizeof(bytes));
			pkt_qpsk_tx_t t;
			pkt_qpsk_tx_start(&t, bytes, nb, 12000);
			size_t n = 0, w;
			while ((w = pkt_qpsk_tx_pcm(&t, pcm + n, 256)) != 0) {
				n += w;
			}
			n -= 13;	// cut a symbol after the last one's centre, as pdn's modulator does
			for (size_t i = 0; i < n; i++) {
				x[m++] = pcm[i];
			}
		}
	} else {
		size_t nb = pkt_il2p_burst(fp, &flen[k * KF], KF, PKT_QPSK_PREAMBLE, 300u * 3600u / 8000u,
					   src == KU_CONT ? 30u * 3600u / 8000u : 4u, bytes, sizeof(bytes));
		pkt_qpsk_tx_t t;
		pkt_qpsk_tx_start(&t, bytes, nb, 12000);
		size_t n = 0, w;
		while ((w = pkt_qpsk_tx_pcm(&t, pcm + n, 256)) != 0) {
			n += w;
		}
		for (size_t i = 0; i < n; i++) {
			x[m++] = pcm[i];
		}
	}
	for (size_t i = 0; i < lead; i++) {
		x[m++] = 0;
	}
	return m;
}

static void write_wav(const char *wavpath)
{
	FILE *f = fopen(wavpath, "wb");
	if (f == NULL) {
		return;
	}
	uint32_t d = (uint32_t)naudio * 2, rr = 36 + d, rate = 8000, br = 16000, fmt = 16;
	uint16_t one = 1, ba = 2, bits = 16;
	fwrite("RIFF", 1, 4, f); fwrite(&rr, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
	fwrite(&one, 2, 1, f); fwrite(&one, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&br, 4, 1, f);
	fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f);
	fwrite(audio, 2, naudio, f);
	fclose(f);
}

// nk key-ups through the channel; *g1: first frames decoded (of nk), *g2: the rest (of nk * (KF - 1))
static void keyup_point(const chan_t *c, int src, unsigned nk, uint64_t seed, const char *wavpath, unsigned *g1,
			unsigned *g2)
{
	static double x[1 << 19];
	static pkt_qpsk_rx_t r;
	keyup_frames(nk, seed);
	ngood = nother = 0;
	naudio = 0;
	memset(fgot, 0, sizeof(fgot));
	rs = seed ^ 0x5555u;
	for (unsigned k = 0; k < nk; k++) {
		size_t nx = keyup_audio(src, k, x, 800);
		naudio = channel(c, x, nx, audio, naudio, sizeof(audio) / 2, 2000 + rnd() % 400);
	}
	if (wavpath != NULL) {
		write_wav(wavpath);
	}
	run_rx(audio, naudio, &r);
	*g1 = *g2 = 0;
	for (unsigned i = 0; i < nf; i++) {
		if (fgot[i]) {
			*(i % KF == 0 ? g1 : g2) += 1;
		}
	}
}

static void keyup_sweep(unsigned nk, const char *wavdir, const char *pdnfile, int only)
{
	static const double cnr[] = {9, 10, 12, 16, INFINITY};
	char path[512];
	if (pdnfile != NULL) {
		size_t n;
		int16_t *raw = load(pdnfile, &n);
		pdn_audio = (float *)raw;
		pdn_len = raw ? n / 2 : 0;
	}
	printf("Key-ups of %u frames (300 ms TXDELAY, then a short preamble), %u key-ups a point: frame 1 of %u / "
	       "frames 2-%u of %u\n", KF, nk, nk, KF, nk * (KF - 1));
	for (int src = 0; src < KU_N; src++) {
		if ((only >= 0 && src != only) || (src == KU_PDN && pdn_audio == NULL)) {
			continue;
		}
		pdn_at = 0;	// the file holds the points in this order
		printf("  %-7s CNR dB", ku_name[src]);
		for (int ch = 0; ch < CH_N; ch++) {
			printf(" %12s", ch_name[ch]);
		}
		printf("\n");
		for (size_t i = 0; i < sizeof(cnr) / sizeof(cnr[0]); i++) {
			printf("  %13.0f ", cnr[i]);
			for (int ch = 0; ch < CH_N; ch++) {
				chan_t c = {ch, cnr[i], 0, 1, -1, -1};
				if (wavdir != NULL) {
					snprintf(path, sizeof(path), "%s/ku_%s_%s_%s.wav", wavdir, ku_name[src], ch_name[ch],
						 isinf(cnr[i]) ? "clean" : (snprintf(path + 400, 16, "%02.0f", cnr[i]), path + 400));
				}
				unsigned g1, g2;
				keyup_point(&c, src, nk, 11000u + (uint64_t)i * 13u + (uint64_t)ch, wavdir ? path : NULL, &g1, &g2);
				printf("   %4u / %3u", g1, g2);
				fflush(stdout);
			}
			printf("\n");
		}
	}
}

// The frames of each point's key-ups, one hex line each, a blank line after each key-up (tools/pdn_keyup renders
// them): the same seeds as keyup_sweep; points in its order (CNR, then channel)
static void keyup_export(unsigned nk)
{
	static const double cnr[] = {9, 10, 12, 16, INFINITY};
	for (size_t i = 0; i < sizeof(cnr) / sizeof(cnr[0]); i++) {
		for (int ch = 0; ch < CH_N; ch++) {
			keyup_frames(nk, 11000u + (uint64_t)i * 13u + (uint64_t)ch);
			for (unsigned f = 0; f < nf; f++) {
				for (size_t b = 0; b < flen[f]; b++) {
					printf("%02x", fdat[f][b]);
				}
				printf("\n");
				if (f % KF == KF - 1) {
					printf("\n");
				}
			}
		}
	}
}

int main(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "keyup") == 0) {
		// keyup [NK] [WAVDIR|-] [PDN.f32|-] [SOURCE]
		const char *wd = argc >= 4 && strcmp(argv[3], "-") != 0 ? argv[3] : NULL;
		const char *pf = argc >= 5 && strcmp(argv[4], "-") != 0 ? argv[4] : NULL;
		int only = -1;
		for (int i = 0; argc >= 6 && i < KU_N; i++) {
			only = strcmp(argv[5], ku_name[i]) == 0 ? i : only;
		}
		keyup_sweep(argc >= 3 ? (unsigned)atoi(argv[2]) : 12, wd, pf, only);
		return 0;
	}
	if (argc >= 2 && strcmp(argv[1], "keyframes") == 0) {
		keyup_export(argc >= 3 ? (unsigned)atoi(argv[2]) : 12);
		return 0;
	}
	if (argc >= 2 && strcmp(argv[1], "sweep") == 0) {
		sweep(argc >= 3 ? (unsigned)atoi(argv[2]) : 50, argc >= 4 ? argv[3] : NULL);
		return 0;
	}
	if (argc >= 5 && strcmp(argv[1], "point") == 0) {
		chan_t c = {atoi(argv[2]), atof(argv[3]), getenv("SHIFT") ? atof(getenv("SHIFT")) : 0, 1, -1, -1};
		printf("%u\n", point(&c, (unsigned)atoi(argv[4]), 100, argc >= 6 ? (uint64_t)atoll(argv[5]) : 7000u, NULL));
		return 0;
	}
	if (argc >= 2 && strcmp(argv[1], "mini") == 0) {
		// A quick look: frames of N at a few points, each channel
		unsigned n = argc >= 3 ? (unsigned)atoi(argv[2]) : 20, tot = 0;
		static const double cn[] = {8, 10, 12, 16, INFINITY};
		// MINI2: the knee points only
		if (getenv("MINI2")) {
			static const struct { int ch; double cnr, sh; } pt[] = {{CH_DATA, 8, 0}, {CH_DATA, 9, 0}, {CH_MIC, 10, 0},
				{CH_MIC, 12, 0}, {CH_MIC, 16, 0}, {CH_MEAS, 10, 0}, {CH_MEAS, 12, 0}, {CH_MEAS, 16, 0},
				{CH_DATA, 12, -50}, {CH_DATA, 12, 20}, {CH_MIC, 14, -20}, {CH_MIC, 14, 50}};
			for (int i = 0; i < 12; i++) {
				chan_t c = {pt[i].ch, pt[i].cnr, pt[i].sh, 1, -1, -1};
				unsigned k = point(&c, n, 100, 5000u + (uint64_t)i * 17u, NULL);
				tot += k;
				printf(" %s%.0f%s:%2u", pt[i].ch == CH_DATA ? "d" : pt[i].ch == CH_MIC ? "m" : "x", pt[i].cnr,
				       pt[i].sh == 0 ? "" : pt[i].sh < 0 ? (pt[i].sh < -30 ? "-50" : "-20") : (pt[i].sh > 30 ? "+50" : "+20"), k);
				fflush(stdout);
			}
			printf(" | %u\n", tot);
			return 0;
		}
		for (int ch = 0; ch < CH_N && !getenv("MINI2"); ch++) {
			printf("%s:", ch_name[ch]);
			for (int i = 0; i < 5; i++) {
				chan_t c = {ch, cn[i], 0, 1, -1, -1};
				unsigned k = point(&c, n, 100, 7000u + (uint64_t)i * 31u + (uint64_t)ch, NULL);
				tot += k;
				printf(" %2u", k);
				fflush(stdout);
			}
			printf("  ");
		}
		static const chan_t xs[] = {{CH_DATA, 12, 50, 1, -1, -1}, {CH_MIC, 12, -20, 1, -1, -1},
					    {CH_DATA, 12, 0, 1, 1, 0}, {CH_DATA, 12, 0, 1, 0, 1}};
		printf("| +50 -20mic txpre rxde:");
		for (int i = 0; i < 4; i++) {
			unsigned k = point(&xs[i], n, 100, 9100u + (uint64_t)i, NULL);
			tot += k;
			printf(" %2u", k);
		}
		printf(" | %u\n", tot);
		return 0;
	}
	if (argc >= 2 && strcmp(argv[1], "ber") == 0) {
		double cnr = argc >= 3 ? atof(argv[2]) : INFINITY;
		unsigned pre = argc >= 4 ? (unsigned)atoi(argv[3]) : 100;
		for (int ch = 0; ch < CH_N; ch++) {
			chan_t c = {ch, cnr == 0 ? INFINITY : cnr, 0, 1, -1, -1};
			ber(&c, pre, 300, 10);
		}
		return 0;
	}
	if (argc >= 6 && strcmp(argv[1], "cal") == 0) {
		vb_hp = atof(argv[2]); vb_hpo = atoi(argv[3]); vb_lp = atof(argv[4]); vb_lpo = atoi(argv[5]);
		for (int pe = 0; pe < 2; pe++) {
			chan_t c = {pe ? CH_MIC : CH_DATA, INFINITY, 0, 1, pe ? -1 : 2, pe ? -1 : 2};
			printf("HP %.0f/%d LP %.0f/%d %s: RS fixes", vb_hp, vb_hpo, vb_lp, vb_lpo, pe ? "pre/de" : "alone");
			for (unsigned pre = 40; pre <= 200; pre += 20) {
				printf(" %d", cap_frame_fixes(&c, pre));
			}
			printf("\n");
		}
		return 0;
	}
	if (argc >= 2 && strcmp(argv[1], "cal") == 0) {
		// The captured frame noise free through band-pass shapes: RS fixes (-1 lost), TX + RX, with pre/de-emphasis
		static const double hp[] = {250, 300, 350, 400}, lp[] = {2600, 2800, 3000, 3200};
		static const int ord[] = {2, 4, 6, 8};
		for (int pe = 0; pe < 2; pe++) {
			printf("%s\n", pe ? "with pre/de-emphasis" : "band-pass alone");
			for (size_t a = 0; a < 4; a++) for (size_t ao = 0; ao < 3; ao++) {
				printf("  HP %3.0f/%d: ", hp[a], ord[ao]);
				for (size_t b = 0; b < 4; b++) for (size_t bo = 0; bo < 4; bo++) {
					vb_hp = hp[a]; vb_hpo = ord[ao]; vb_lp = lp[b]; vb_lpo = ord[bo];
					chan_t c = {pe ? CH_MIC : CH_DATA, INFINITY, 0, 1, pe ? -1 : 2, pe ? -1 : 2};
					printf("%2d", cap_frame_fixes(&c, 100));
				}
				printf("\n");
			}
		}
		return 0;
	}
	if (argc >= 2 && strcmp(argv[1], "decode") == 0) {
		unsigned tot = 0;
		for (int i = 2; i < argc; i++) {
			tot += decode_file(argv[i], false);
		}
		printf("%u frames\n", tot);
		return 0;
	}
	quick();
	printf("%d checks, %d failed\n", checks, fails);
	return fails != 0;
}
