// OFDM-FM (src/pkt/pkt_ofdm.c) end to end at 24 kHz: our modulator, a channel (gain, polarity, DC offset, a sample
// clock error and fractional delay by band-limited resampling, the receive chain's 6 kHz roll-off, white or
// FM-shaped noise), our demodulator. Also the pieces against known values, and two tools for the interop runs on
// the build VM (tools/ofdm_interop.sh):
//   test_ofdm --render out.s16     10 frames as pdn-soundmodem's Samples tool sends them, raw int16 at 24 kHz
//   test_ofdm --decode in.s16      decode raw int16 at 24 kHz, one line a frame
//   test_ofdm --render-random out.s16 SEED COUNT / --check in.s16 SEED COUNT
//                                  random frames 16..400 bytes in keyups of three contiguous bursts, and decoding
//                                  them back counting matches (tools/ofdm_pdn.fsx makes the same frames for pdn)
#define _DEFAULT_SOURCE	// M_PI
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/pkt/pkt_ofdm.h"
#include "../src/pkt/pkt_ofdm_dsp.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rs = 0x0FD31u;
static uint32_t rnd(void)
{
	rs ^= rs << 13;
	rs ^= rs >> 17;
	rs ^= rs << 5;
	return rs;
}
static double gauss(void)
{
	double u = (rnd() + 1.0) / 4294967297.0, v = (rnd() + 1.0) / 4294967297.0;
	return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

// --- Frames: what we send and what came back ---
#define MAXF	64
static uint8_t sent[MAXF][PKT_OFDM_MAX_PAYLOAD];
static size_t sent_n[MAXF];
static bool got[MAXF];
static int nsent, ngot, nbad;
static bool verbose;

static void on_frame(const uint8_t *p, size_t n, void *ctx)
{
	(void)ctx;
	for (int i = 0; i < nsent; i++) {
		if (!got[i] && sent_n[i] == n && !memcmp(sent[i], p, n)) {
			got[i] = true;
			ngot++;
			return;
		}
	}
	nbad++;
}

// pdn-soundmodem's Samples tool's frame: TEST <- Q0AAA UI, "PDN <mode> #NN len=L " then A..Z
static size_t pdn_frame(uint8_t *f, const char *mode, int seq, int len)
{
	static const char *call[2] = {"TEST", "Q0AAA"};
	size_t n = 0;
	for (int a = 0; a < 2; a++) {
		for (int i = 0; i < 6; i++) {
			f[n++] = (uint8_t)((i < (int)strlen(call[a]) ? call[a][i] : ' ') << 1);
		}
		f[n++] = (uint8_t)(((a ? 0 : 1) << 7) | 0x60 | (a ? 1 : 0));
	}
	f[n++] = 0x03;
	f[n++] = 0xF0;
	char tag[64];
	int tl = snprintf(tag, sizeof(tag), "PDN %s #%02d len=%d ", mode, seq, len);
	for (int i = 0; i < len; i++) {
		f[n++] = (uint8_t)(i < tl ? tag[i] : 'A' + (i - tl) % 26);
	}
	return n;
}

// --- Audio ---
static int16_t *aud;
static size_t naud, capaud;
static void put(const int16_t *s, size_t n)
{
	if (naud + n > capaud) {
		capaud = (naud + n) * 2;
		aud = realloc(aud, capaud * sizeof(*aud));
	}
	memcpy(aud + naud, s, n * sizeof(*s));
	naud += n;
}
static void silence(size_t n)
{
	int16_t z[256] = {0};
	while (n) {
		size_t k = n < 256 ? n : 256;
		put(z, k);
		n -= k;
	}
}

static pkt_ofdm_tx_t tx;
static pkt_ofdm_rx_t rx;

static void modulate(pkt_ofdm_mode_t m, const uint8_t *f, size_t n, int16_t amp, unsigned lead)
{
	CHECK(pkt_ofdm_tx_start(&tx, m, f, n, amp, lead), "tx_start %zu", n);
	int16_t b[700];
	size_t k;
	while ((k = pkt_ofdm_tx_pcm(&tx, b, sizeof(b) / sizeof(b[0]))) > 0) {
		put(b, k);
	}
}

static void send(pkt_ofdm_mode_t m, const uint8_t *f, size_t n, int16_t amp, unsigned lead)
{
	if (nsent < MAXF) {
		memcpy(sent[nsent], f, n);
		sent_n[nsent] = n;
		got[nsent] = false;
		nsent++;
	}
	modulate(m, f, n, amp, lead);
}

// --- Channel ---
typedef struct {
	double gain;		// x, negative inverts
	double dc;		// counts
	double ppm;		// their clock against ours
	double delay;		// samples
	double snr;		// dB against the signal's mean power over the bursts, 99 = none
	bool fm_noise;		// noise rising 6 dB/octave (a discriminator's) instead of white
	bool lpf;		// the receive chain: 2-pole Butterworth, -3 dB at 6 kHz
} chan_t;

static double sinc(double x)
{
	return fabs(x) < 1e-9 ? 1.0 : sin(M_PI * x) / (M_PI * x);
}

static int16_t *channel(const chan_t *c, const int16_t *in, size_t n, size_t *nout)
{
	double ratio = 1.0 + c->ppm * 1e-6;	// their samples per ours
	size_t m = (size_t)((double)n / ratio) - 40;
	double *y = calloc(m, sizeof(double));
	double pw = 0;
	size_t on = 0;
	for (size_t i = 0; i < m; i++) {
		double t = (double)i * ratio - c->delay, acc = 0;
		long k0 = (long)floor(t);
		for (long k = k0 - 15; k <= k0 + 16; k++) {
			if (k >= 0 && k < (long)n) {
				double x = t - (double)k;
				acc += in[k] * sinc(x) * (0.5 + 0.5 * cos(M_PI * x / 16.5));
			}
		}
		y[i] = acc;
		if (fabs(acc) > 1) {
			pw += acc * acc;
			on++;
		}
	}
	if (c->lpf) {	// bilinear Butterworth, fc 6 kHz at 24 kHz
		double k = tan(M_PI * 6000.0 / 24000.0), q = sqrt(2.0), nrm = 1.0 / (1 + k * q + k * k);
		double b0 = k * k * nrm, b1 = 2 * b0, b2 = b0, a1 = 2 * (k * k - 1) * nrm, a2 = (1 - k * q + k * k) * nrm;
		double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
		for (size_t i = 0; i < m; i++) {
			double o = b0 * y[i] + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
			x2 = x1;
			x1 = y[i];
			y2 = y1;
			y1 = o;
			y[i] = o;
		}
	}
	double sigma = c->snr < 99 && on ? sqrt(pw / (double)on / pow(10, c->snr / 10)) : 0;
	double prev = 0;
	int16_t *out = malloc(m * sizeof(int16_t));
	for (size_t i = 0; i < m; i++) {
		double w = gauss() * sigma;
		if (c->fm_noise) {	// first difference: power x 2 (1 - cos w); over 0..pi its mean is 2
			double d = (w - prev) / sqrt(2.0);
			prev = w;
			w = d;
		}
		double v = (y[i] + w) * c->gain + c->dc;
		out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : lrint(v));
	}
	free(y);
	*nout = m;
	return out;
}

static void reset_frames(void)
{
	nsent = ngot = nbad = 0;
	naud = 0;
}

static void rx_all(const int16_t *s, size_t n)
{
	pkt_ofdm_rx_init(&rx, on_frame, NULL);
	for (size_t i = 0; i < n;) {	// odd block sizes, as a DMA would give them
		size_t k = 1 + rnd() % 900;
		k = k > n - i ? n - i : k;
		pkt_ofdm_rx(&rx, s + i, k);
		i += k;
	}
	pkt_ofdm_rx(&rx, (const int16_t[2048]){0}, 2048);	// flush the last burst
}

static int lens[] = {16, 40, 100, 200, 300, 400, 23, 77, 150, 255};
static int short_lens[] = {16, 30, 50, 70, 90, 110, 23, 77, 60, 100};	// QPSK rate 1/2: 4 symbols hold 118 bytes

// One run: nframes frames in mode m through channel c; returns frames decoded
static int run(const char *name, pkt_ofdm_mode_t m, const chan_t *c, int nframes, bool contiguous, bool expect_all)
{
	reset_frames();
	silence(5000);
	for (int i = 0; i < nframes; i++) {
		uint8_t f[PKT_OFDM_MAX_PAYLOAD];
		int len = m.bits < 6 ? short_lens[i % 10] : lens[i % 10];
		for (int j = 0; j < len; j++) {
			f[j] = (uint8_t)rnd();
		}
		f[0] = (uint8_t)i;	// distinct
		send(m, f, (size_t)len, 26000, contiguous && i % 3 ? 0 : 2);
		if (!contiguous || i % 3 == 2) {
			silence(3000 + rnd() % 4000);
		}
	}
	silence(4000);
	size_t nout;
	int16_t *o = channel(c, aud, naud, &nout);
	rx_all(o, nout);
	free(o);
	printf("%-44s %2d/%2d frames  (syncs %u headers %u crc_fail %u retries %u skipped %u bad %d) ppm %d snr %d dB\n",
	       name, ngot, nsent, rx.st.syncs, rx.st.headers, rx.st.crc_fail, rx.st.retries, rx.st.skipped, nbad,
	       rx.st.ppm, rx.st.snr_db);
	if (expect_all) {
		CHECK(ngot == nsent && nbad == 0, "%s: %d of %d", name, ngot, nsent);
	}
	return ngot;
}

// --- Pieces ---
typedef struct {
	const int8_t *l;
	const ofdm_code_t *c;
} llr_t;

static void test_llr(void *v, uint32_t t, int32_t *l1, int32_t *l2)
{
	const llr_t *x = v;
	uint32_t q = t / x->c->period, r = t % x->c->period;
	*l1 = *l2 = 0;
	for (unsigned j = 0; j < x->c->kept; j++) {
		if (x->c->step[j] == r) {
			int32_t l = x->l[q * x->c->kept + j];
			*(x->c->ab[j] ? l2 : l1) = l;
		}
	}
}

static void test_pieces(void)
{
	// FFT: a tone at bin 37 and back
	static int32_t x[1024];
	for (int n = 0; n < 1024; n++) {
		x[n] = (int32_t)lrint(10000 * cos(2 * M_PI * 37 * n / 1024 + 0.3));
	}
	ofdm_rfft(x);
	double re = x[74], im = x[75];
	CHECK(fabs(re - 5120000 * cos(0.3)) < 2000 && fabs(im - 5120000 * sin(0.3)) < 2000, "rfft bin 37 %f %f", re, im);
	int32_t worst = 0;
	for (int k = 1; k < 512; k++) {
		if (k != 37) {
			worst = abs(x[2 * k]) > worst ? abs(x[2 * k]) : worst;
		}
	}
	CHECK(worst < 600, "rfft leakage %d", worst);
	memset(x, 0, sizeof(x));
	x[2 * 50] = 1000;
	x[2 * 50 + 1] = -500;
	ofdm_irfft(x);	// 2 Re((1000 - 500j) e^(j 2 pi 50 n / 1024))
	double e = 0;
	for (int n = 0; n < 1024; n++) {
		double want = 2 * (1000 * cos(2 * M_PI * 50 * n / 1024) + 500 * sin(2 * M_PI * 50 * n / 1024));
		e = fmax(e, fabs(x[n] - want));
	}
	CHECK(e < 8, "irfft error %f", e);
	// Interleaver strides: ChooseB(104) = 67 (pdn's header), and the IEEE floor cases
	CHECK(ofdm_gp_b(104) == 67, "gp b 104 = %u", ofdm_gp_b(104));
	CHECK(ofdm_gp_b(12393) == 7669, "gp b 12393 = %u", ofdm_gp_b(12393));	// floor(12393 / 1.62) = 7649 in double
	// atan2 / cossin
	for (int i = 0; i < 64; i++) {
		double a = (i - 32) * 0.098;
		int32_t c, s;
		ofdm_cossin((uint32_t)(int32_t)lrint(a / (2 * M_PI) * 4294967296.0), &c, &s);
		CHECK(fabs(c - 32767 * cos(a)) < 4 && fabs(s - 32767 * sin(a)) < 4, "cossin %f", a);
		double t = ofdm_atan2((int64_t)lrint(sin(a) * 1e9), (int64_t)lrint(cos(a) * 1e9)) / 4294967296.0 * 2 * M_PI;
		CHECK(fabs(t - a) < 0.002, "atan2 %f -> %f", a, t);
	}
	// Coding: encode then Viterbi with clean LLRs, every rate
	static const unsigned ids[] = {1, 2, 3, 4, 5, 6, 8, 9};
	for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		ofdm_code_t c;
		CHECK(ofdm_code_init(&c, ids[i]), "code %u", ids[i]);
		uint8_t in[40], out[40] = {0};
		for (int j = 0; j < 40; j++) {
			in[j] = (uint8_t)rnd();
		}
		uint32_t nb = 320, nc = ofdm_coded_bits(&c, nb);
		static int8_t l[1024];
		for (uint32_t j = 0; j < nc; j++) {
			l[j] = ofdm_coded_bit(&c, in, nb, j) ? -40 : 40;
		}
		for (uint32_t j = 5; j < nc; j += c.kept > 4 ? 97 : 41) {	// a few errors
			l[j] = (int8_t)-l[j];
		}
		static ofdm_vit_t v;
		llr_t ctx = {l, &c};
		ofdm_viterbi(&v, &c, nb, test_llr, &ctx, out);
		CHECK(!memcmp(in, out, 40), "viterbi coding %u", ids[i]);
	}
}

// --- Tools ---
static int render(const char *path)
{
	reset_frames();
	static const int plen[10] = {10, 30, 50, 70, 90, 110, 130, 150, 175, 200};
	silence(24000 * 150 / 1000);
	for (int i = 0; i < 10; i++) {
		uint8_t f[300];
		size_t n = pdn_frame(f, "ofdm-fm-6k-fast", i + 1, plen[i]);
		send(PKT_OFDM_6K_FAST, f, n, 26000, 2);	// TXDELAY 50 ms: two symbols, as pdn
		silence(24000 * 300 / 1000);
	}
	FILE *fp = fopen(path, "wb");
	if (!fp || fwrite(aud, sizeof(*aud), naud, fp) != naud) {
		perror(path);
		return 1;
	}
	fclose(fp);
	printf("rendered %d frames, %zu samples at 24 kHz to %s\n", nsent, naud, path);
	return 0;
}

static void print_frame(const uint8_t *p, size_t n, void *ctx)
{
	(void)ctx;
	ngot++;
	printf("frame %3zu bytes: ", n);
	for (size_t i = 16; i < n && i < 60; i++) {
		putchar(p[i] >= 32 && p[i] < 127 ? p[i] : '.');
	}
	printf("\n");
}

static int decode(const char *path)
{
	FILE *fp = fopen(path, "rb");
	if (!fp) {
		perror(path);
		return 1;
	}
	reset_frames();
	int16_t b[4096];
	size_t k;
	pkt_ofdm_rx_init(&rx, print_frame, NULL);
	while ((k = fread(b, sizeof(b[0]), 4096, fp)) > 0) {
		pkt_ofdm_rx(&rx, b, k);
	}
	fclose(fp);
	memset(b, 0, sizeof(b));
	pkt_ofdm_rx(&rx, b, 4096);
	printf("%s: %d frames (syncs %u headers %u crc_fail %u retries %u skipped %u) ppm %d snr %d dB\n", path, ngot,
	       rx.st.syncs, rx.st.headers, rx.st.crc_fail, rx.st.retries, rx.st.skipped, rx.st.ppm, rx.st.snr_db);
	return 0;
}

// The frames tools/ofdm_pdn.fsx makes: xorshift32 from SEED, lengths cycling through lens[], index in bytes 0-1
static void random_frames(uint32_t seed, int count)
{
	reset_frames();
	for (int i = 0; i < count && i < MAXF; i++) {
		size_t n = (size_t)lens[i % 10];
		for (size_t j = 0; j < n; j++) {
			seed ^= seed << 13;
			seed ^= seed >> 17;
			seed ^= seed << 5;
			sent[i][j] = (uint8_t)seed;
		}
		sent[i][0] = (uint8_t)i;
		sent[i][1] = (uint8_t)(i >> 8);
		sent_n[i] = n;
		got[i] = false;
		nsent++;
	}
}

static int render_random(const char *path, uint32_t seed, int count)
{
	random_frames(seed, count);
	silence(4800);
	for (int i = 0; i < nsent; i++) {
		modulate(PKT_OFDM_6K_FAST, sent[i], sent_n[i], 26000, i % 3 ? 0 : 2);
		if (i % 3 == 2) {
			silence(7200);
		}
	}
	silence(4800);
	FILE *fp = fopen(path, "wb");
	if (!fp || fwrite(aud, sizeof(*aud), naud, fp) != naud) {
		perror(path);
		return 1;
	}
	fclose(fp);
	printf("rendered %d frames, %zu samples at 24 kHz\n", nsent, naud);
	return 0;
}

static int check(const char *path, uint32_t seed, int count)
{
	random_frames(seed, count);
	FILE *fp = fopen(path, "rb");
	if (!fp) {
		perror(path);
		return 1;
	}
	int16_t b[4096];
	size_t k;
	pkt_ofdm_rx_init(&rx, on_frame, NULL);
	while ((k = fread(b, sizeof(b[0]), 4096, fp)) > 0) {
		pkt_ofdm_rx(&rx, b, k);
	}
	fclose(fp);
	memset(b, 0, sizeof(b));
	pkt_ofdm_rx(&rx, b, 4096);
	printf("%d/%d frames, %d others (syncs %u headers %u crc_fail %u retries %u skipped %u) ppm %d snr %d dB\n",
	       ngot, nsent, nbad, rx.st.syncs, rx.st.headers, rx.st.crc_fail, rx.st.retries, rx.st.skipped, rx.st.ppm,
	       rx.st.snr_db);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 5 && !strcmp(argv[1], "--render-random")) {
		return render_random(argv[2], (uint32_t)strtoul(argv[3], NULL, 0), atoi(argv[4]));
	}
	if (argc == 5 && !strcmp(argv[1], "--check")) {
		return check(argv[2], (uint32_t)strtoul(argv[3], NULL, 0), atoi(argv[4]));
	}
	if (argc == 3 && !strcmp(argv[1], "--render")) {
		return render(argv[2]);
	}
	if (argc == 3 && !strcmp(argv[1], "--decode")) {
		return decode(argv[2]);
	}
	verbose = argc > 1 && !strcmp(argv[1], "-v");
	printf("tx %zu bytes, rx %zu bytes\n", sizeof(pkt_ofdm_tx_t), sizeof(pkt_ofdm_rx_t));
	test_pieces();
	const pkt_ofdm_mode_t fast = PKT_OFDM_6K_FAST;
	chan_t c = {.gain = 1, .snr = 99};
	run("6k-fast clean", fast, &c, 20, false, true);
	c = (chan_t){.gain = -0.3, .dc = 800, .ppm = 20, .delay = 0.37, .snr = 30, .lpf = true};
	run("6k-fast x-0.3 dc+800 +20ppm 30dB lpf", fast, &c, 20, false, true);
	c = (chan_t){.gain = 1.8, .dc = -300, .ppm = -20, .delay = 0.81, .snr = 27, .lpf = true};
	run("6k-fast x1.8 dc-300 -20ppm 27dB lpf", fast, &c, 20, false, true);
	c = (chan_t){.gain = 0.7, .ppm = 15, .delay = 0.5, .snr = 27, .fm_noise = true, .lpf = true};
	run("6k-fast fm-noise 27dB +15ppm lpf", fast, &c, 20, false, true);
	c = (chan_t){.gain = -1, .ppm = 20, .snr = 30, .lpf = true};
	run("6k-fast contiguous bursts +20ppm 30dB", fast, &c, 21, true, true);
	c = (chan_t){.gain = 0.05, .ppm = -10, .snr = 30, .lpf = true};
	run("6k-fast x0.05 (weak level) 30dB", fast, &c, 10, false, true);
	c = (chan_t){.gain = 1, .ppm = 20, .snr = 14, .lpf = true};
	run("6k (QPSK 1/2) +20ppm 14dB", PKT_OFDM_6K, &c, 10, false, false);
	c = (chan_t){.gain = 1, .ppm = -20, .snr = 12, .lpf = true};
	run("narrow (QPSK 1/2) -20ppm 12dB", PKT_OFDM_NARROW, &c, 10, false, false);
	printf("6k-fast against white noise (20 frames each, +20 ppm, 6 kHz roll-off):\n");
	for (int snr = 10; snr <= 20; snr += 2) {
		char name[64];
		snprintf(name, sizeof(name), "  %d dB", snr);
		c = (chan_t){.gain = 1, .ppm = 20, .snr = snr, .lpf = true};
		run(name, fast, &c, 20, false, false);
	}
	printf("%d checks, %d failures\n", checks, fails);
	return fails != 0;
}
