// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A WhatsPac client (pkt_wps.h)
#include "pkt_wps.h"

#include <string.h>

#include "pkt_json.h"
#include "tinf.h"

#define CONNECT_MS	90000u	// the link layer gives up sooner (its retries): a backstop
#define NODE_QUIET_MS	1500u	// connected to the node: its text over for this long, then the application command
#define NODE_MAX_MS	20000u	// ... or this long after connecting, whatever it says
#define HOP_MS		60000u	// a command that connects onward ("C SIPBPQ"): its "Connected to" within this long
#define APP_MS		3000u	// the command sent, nothing that says WPS is there: send the connect object anyway
#define APP_SETTLE_MS	1000u	// connected to WPS's own callsign: the node passes our callsign to WPS first
#define REPLY_MS	90000u	// the connect object's answer, at 1200 baud through nodes
#define SYNC_QUIET_MS	3000u	// the catch-up is over when WPS has said nothing for this long (as the clients do)

static const uint8_t D_OUT[4] = { 0xC3, 0x83, 0xC2, 0x80 };	// what WPS's inbound check matches (the plan's quirk)

// ---- base64 ----

static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static size_t b64_enc(const uint8_t *in, size_t n, uint8_t *out)
{
	size_t k = 0;
	for (size_t i = 0; i < n; i += 3) {
		uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
		out[k++] = (uint8_t)b64[v >> 18 & 63];
		out[k++] = (uint8_t)b64[v >> 12 & 63];
		out[k++] = i + 1 < n ? (uint8_t)b64[v >> 6 & 63] : '=';
		out[k++] = i + 2 < n ? (uint8_t)b64[v & 63] : '=';
	}
	return k;
}

static int b64_val(uint8_t c)
{
	return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 :
	       c == '+' ? 62 : c == '/' ? 63 : -1;
}

// In place (the output is shorter); the length, or -1 when it isn't base64
static long b64_dec(uint8_t *s, size_t n)
{
	size_t k = 0, q = 0;
	uint32_t v = 0;
	for (size_t i = 0; i < n; i++) {
		if (s[i] == '=')
			break;
		int d = b64_val(s[i]);
		if (d < 0)
			return -1;
		v = v << 6 | (uint32_t)d;
		if (++q == 4) {
			s[k++] = (uint8_t)(v >> 16);
			s[k++] = (uint8_t)(v >> 8);
			s[k++] = (uint8_t)v;
			q = 0;
			v = 0;
		}
	}
	if (q == 1)
		return -1;
	if (q == 2) {
		s[k++] = (uint8_t)(v >> 4);
	} else if (q == 3) {
		s[k++] = (uint8_t)(v >> 10);
		s[k++] = (uint8_t)(v >> 2);
	}
	return (long)k;
}

// ---- framing ----

size_t pkt_wps_frame(const char *json, size_t n, uint8_t *out, size_t cap, uint8_t *zbuf, size_t zcap, uint16_t *work,
		     bool compress)
{
	size_t z = compress ? pkt_zlib_compress((const uint8_t *)json, n, zbuf, zcap, work) : 0;
	size_t zl = z != 0 ? 8u + (z + 2u) / 3u * 4u + 2u : (size_t)-1;
	if (z != 0 && zl < n + 2u && zl <= cap) {
		memcpy(out, D_OUT, 4);
		size_t k = 4 + b64_enc(zbuf, z, out + 4);
		memcpy(out + k, D_OUT, 4);
		k += 4;
		out[k++] = '\r';
		out[k++] = '\n';
		return k;
	}
	if (n + 2u > cap)
		return 0;
	memcpy(out, json, n);
	out[n] = '\r';
	out[n + 1] = '\n';
	return n + 2u;
}

// The delimiter around a compressed line: its length, 0 for none (the 4-byte form first: it starts C3 83, not C3 80)
static size_t delim(const uint8_t *s, size_t n)
{
	static const uint8_t d2[2] = { 0xC3, 0x80 };
	if (n >= 8 && memcmp(s, D_OUT, 4) == 0 && memcmp(s + n - 4, D_OUT, 4) == 0)
		return 4;
	if (n >= 4 && memcmp(s, d2, 2) == 0 && memcmp(s + n - 2, d2, 2) == 0)
		return 2;
	if (n >= 2 && s[0] == 0xC0 && s[n - 1] == 0xC0)
		return 1;
	return 0;
}

bool pkt_wps_unframe(uint8_t *line, size_t n, char *json, size_t cap, const char **out, size_t *outn)
{
	size_t d = delim(line, n);
	if (d == 0) {
		*out = (const char *)line;
		*outn = n;
		return true;
	}
	long b = b64_dec(line + d, n - 2 * d);
	if (b <= 0 || cap < 2)
		return false;
	unsigned int len = (unsigned int)cap - 1u;
	if (tinf_zlib_uncompress(json, &len, line + d, (unsigned int)b) != TINF_OK)
		return false;
	json[len] = 0;
	*out = json;
	*outn = len;
	return true;
}

// ---- the session ----

static void set_state(pkt_wps_t *w, uint8_t st, const char *status)
{
	w->state = st;
	if (status != NULL) {
		strncpy(w->status, status, sizeof w->status - 1);
		w->status[sizeof w->status - 1] = 0;
	}
	w->changes++;
	memset(&w->ev, 0, sizeof w->ev);
	w->ev.type = PKT_WPS_EV_STATE;
	strncpy(w->ev.text, w->status, sizeof w->ev.text - 1);
	if (w->ops->event != NULL)
		w->ops->event(&w->ev, w->ctx);
}

static pkt_wps_ev_t *ev_new(pkt_wps_t *w, uint8_t type, uint32_t now_ms)
{
	memset(&w->ev, 0, sizeof w->ev);
	w->ev.type = type;
	w->ev.at_ms = now_ms;
	return &w->ev;
}

static void ev_send(pkt_wps_t *w)
{
	w->changes++;
	if (w->ops->event != NULL)
		w->ops->event(&w->ev, w->ctx);
}

void pkt_wps_init(pkt_wps_t *w, const pkt_wps_ops_t *ops, void *ctx)
{
	memset(w, 0, sizeof(*w));
	w->ops = ops;
	w->ctx = ctx;
#if !(defined(CONFIG_PKT_WPS_SCRATCH) && CONFIG_PKT_WPS_SCRATCH)
	pkt_wps_buffers(w, w->line_store, sizeof w->line_store, w->json_store, sizeof w->json_store);
#endif
}

void pkt_wps_buffers(pkt_wps_t *w, uint8_t *line, uint16_t line_cap, char *json, uint16_t json_cap)
{
	if (line == NULL || json == NULL) {
		if (w->state != PKT_WPS_IDLE && w->state != PKT_WPS_FAILED) {
			w->ops->disconnect(w->ctx);
			set_state(w, PKT_WPS_FAILED, "Memory taken");
		}
		line = NULL;
		json = NULL;
		line_cap = json_cap = 0;
	}
	w->len = 0;
	w->line = line;
	w->json = json;
	w->line_cap = line_cap;
	w->json_cap = json_cap;
}

static void copy(char *d, size_t cap, const char *s)
{
	size_t n = 0;
	while (s != NULL && s[n] && n + 1 < cap) {
		d[n] = s[n];
		n++;
	}
	d[n] = 0;
}

bool pkt_wps_open(pkt_wps_t *w, const char *target, const char *app, const char *mycall, const char *name,
		  const pkt_wps_base_t *base, uint32_t now_ms)
{
	if (w->state != PKT_WPS_IDLE && w->state != PKT_WPS_FAILED)
		return false;
	if (w->line == NULL || w->json == NULL) {
		set_state(w, PKT_WPS_FAILED, "No memory");
		return false;
	}
	size_t n = 0;
	for (; mycall[n] && mycall[n] != '-' && n + 1 < sizeof w->mycall; n++)
		w->mycall[n] = (char)(mycall[n] >= 'a' && mycall[n] <= 'z' ? mycall[n] - 32 : mycall[n]);
	w->mycall[n] = 0;
	copy(w->name, sizeof w->name, name);
	copy(w->app, sizeof w->app, app);
	if (base != NULL)
		w->base = *base;
	else
		memset(&w->base, 0, sizeof w->base);
	w->len = 0;
	w->app_at = 0;
	w->discard = w->ue_sent = w->hop_wait = false;
	if (n == 0 || !w->ops->connect(target, w->ctx)) {
		set_state(w, PKT_WPS_FAILED, "Can't connect");
		return false;
	}
	w->deadline = now_ms + CONNECT_MS;
	set_state(w, PKT_WPS_CONNECTING, "Connecting");
	return true;
}

void pkt_wps_close(pkt_wps_t *w, uint32_t now_ms)
{
	if (w->state == PKT_WPS_IDLE || w->state == PKT_WPS_FAILED)
		return;
	w->ops->disconnect(w->ctx);
	w->deadline = now_ms + 10000u;
	set_state(w, PKT_WPS_CLOSING, "Leaving");
}

bool pkt_wps_send_json(pkt_wps_t *w, const char *json, size_t n)
{
	if (w->state < PKT_WPS_APP || w->state > PKT_WPS_LIVE)
		return false;
	size_t k = pkt_wps_frame(json, n, w->frame, sizeof w->frame, w->zbuf, sizeof w->zbuf, w->work, w->compress);
	if (k == 0 || !w->ops->send(w->frame, k, w->ctx))
		return false;
	w->st.sent++;
	w->st.sent_compressed += w->frame[0] == D_OUT[0];
	return true;
}

static bool send_w(pkt_wps_t *w, pjw_t *j)
{
	size_t n = pjw_done(j);
	return n != 0 && pkt_wps_send_json(w, w->tx, n);
}

static void send_connect(pkt_wps_t *w, uint32_t now_ms)
{
	pjw_t j;
	pjw_init(&j, w->tx, sizeof w->tx);
	pjw_obj(&j);
	pjw_key(&j, "t"); pjw_str(&j, "c");
	pjw_key(&j, "n"); pjw_str(&j, w->name[0] ? w->name : w->mycall);
	pjw_key(&j, "c"); pjw_str(&j, w->mycall);
	pjw_key(&j, "lm"); pjw_i64(&j, w->base.lm);
	pjw_key(&j, "le"); pjw_i64(&j, w->base.le);
	pjw_key(&j, "led"); pjw_i64(&j, w->base.led);
	pjw_key(&j, "lhts"); pjw_i64(&j, w->base.lhts);
	pjw_key(&j, "lcts"); pjw_i64(&j, w->base.lcts);
	pjw_key(&j, "v"); pjw_str(&j, PKT_WPS_VERSION);
	pjw_key(&j, "cc");
	pjw_arr(&j);
	for (uint8_t i = 0; i < w->base.nch && i < PKT_WPS_CHANNELS; i++) {
		pjw_obj(&j);
		pjw_key(&j, "cid"); pjw_i64(&j, w->base.ch[i].cid);
		pjw_key(&j, "lp"); pjw_i64(&j, w->base.ch[i].lp);
		pjw_key(&j, "le"); pjw_i64(&j, w->base.ch[i].le);
		pjw_key(&j, "led"); pjw_i64(&j, w->base.ch[i].led);
		pjw_end(&j);
	}
	pjw_end(&j);
	pjw_end(&j);
	w->state = PKT_WPS_HANDSHAKE;	// send_json takes APP..LIVE; the state moves first so a refusal shows below
	if (!send_w(w, &j)) {
		w->ops->disconnect(w->ctx);
		w->deadline = now_ms + 10000u;
		set_state(w, PKT_WPS_CLOSING, "Couldn't send");
		return;
	}
	w->deadline = now_ms + REPLY_MS;
	w->c_ms = now_ms;	// WPS stamps its last_connected as it takes this (just after): EV_TIME's reference
	set_state(w, PKT_WPS_HANDSHAKE, "Logging in");
}

static bool simple(pkt_wps_t *w, const char *t, const char *k1, int64_t v1, const char *k2, int64_t v2,
		   const char *k3, int64_t v3)
{
	pjw_t j;
	pjw_init(&j, w->tx, sizeof w->tx);
	pjw_obj(&j);
	pjw_key(&j, "t"); pjw_str(&j, t);
	if (k1 != NULL) { pjw_key(&j, k1); pjw_i64(&j, v1); }
	if (k2 != NULL) { pjw_key(&j, k2); pjw_i64(&j, v2); }
	if (k3 != NULL) { pjw_key(&j, k3); pjw_i64(&j, v3); }
	pjw_end(&j);
	return send_w(w, &j);
}

bool pkt_wps_message(pkt_wps_t *w, const char *to, const char *text, int64_t ts_s, const char *reply_id)
{
	pjw_t j;
	pjw_init(&j, w->tx, sizeof w->tx);
	pjw_obj(&j);
	pjw_key(&j, "t"); pjw_str(&j, "m");
	pjw_key(&j, "fc"); pjw_str(&j, w->mycall);
	pjw_key(&j, "tc"); pjw_str(&j, to);
	pjw_key(&j, "m"); pjw_str(&j, text);
	pjw_key(&j, "ts"); pjw_i64(&j, ts_s);
	if (reply_id != NULL && reply_id[0]) {
		pjw_key(&j, "r");
		pjw_str(&j, reply_id);
	}
	pjw_end(&j);
	return send_w(w, &j);
}

bool pkt_wps_post(pkt_wps_t *w, int32_t cid, const char *text, int64_t ts_ms, int64_t reply_ts, const char *reply_from)
{
	pjw_t j;
	pjw_init(&j, w->tx, sizeof w->tx);
	pjw_obj(&j);
	pjw_key(&j, "t"); pjw_str(&j, "cp");
	pjw_key(&j, "cid"); pjw_i64(&j, cid);
	pjw_key(&j, "fc"); pjw_str(&j, w->mycall);
	pjw_key(&j, "ts"); pjw_i64(&j, ts_ms);
	pjw_key(&j, "p"); pjw_str(&j, text);
	if (reply_ts != 0 && reply_from != NULL && reply_from[0]) {
		pjw_key(&j, "rts"); pjw_i64(&j, reply_ts);
		pjw_key(&j, "rfc"); pjw_str(&j, reply_from);
	}
	pjw_end(&j);
	return send_w(w, &j);
}

bool pkt_wps_subscribe(pkt_wps_t *w, int32_t cid, bool on, int64_t last_post)
{
	return simple(w, "cs", "s", on, "cid", cid, "lcp", last_post);
}

bool pkt_wps_fetch_posts(pkt_wps_t *w, int32_t cid, int32_t count) { return simple(w, "cpb", "cid", cid, "pc", count, NULL, 0); }
bool pkt_wps_unpause(pkt_wps_t *w, int32_t cid, int32_t count) { return simple(w, "cu", "cid", cid, "pc", count, NULL, 0); }
bool pkt_wps_channel_list(pkt_wps_t *w) { return simple(w, "chl", "lcts", w->base.lcts, NULL, 0, NULL, 0); }
bool pkt_wps_keepalive(pkt_wps_t *w) { return simple(w, "k", NULL, 0, NULL, 0, NULL, 0); }

bool pkt_wps_enquire(pkt_wps_t *w, const char *call)
{
	pjw_t j;
	pjw_init(&j, w->tx, sizeof w->tx);
	pjw_obj(&j);
	pjw_key(&j, "t"); pjw_str(&j, "ue");
	pjw_key(&j, "c"); pjw_str(&j, call);
	pjw_end(&j);
	return send_w(w, &j);
}

// ---- frames in ----

static pkt_wps_chan_t *chan(pkt_wps_t *w, int32_t cid)
{
	for (uint8_t i = 0; i < w->base.nch; i++)
		if (w->base.ch[i].cid == cid)
			return &w->base.ch[i];
	return NULL;
}

static void message(pkt_wps_t *w, pj_val_t m, bool batch, uint32_t now_ms)
{
	pkt_wps_ev_t *e = ev_new(w, PKT_WPS_EV_MESSAGE, now_ms);
	e->flag = batch;
	pj_get_str(m, "fc", e->from, sizeof e->from);
	pj_get_str(m, "tc", e->to, sizeof e->to);
	pj_get_str(m, "m", e->text, sizeof e->text);
	pj_get_str(m, "_id", e->id, sizeof e->id);
	pj_get_str(m, "r", e->reply, sizeof e->reply);
	e->ts = pj_get_i64(m, "ts", 0);
	if (e->ts > w->base.lm)
		w->base.lm = e->ts;
	ev_send(w);
}

static void post(pkt_wps_t *w, pj_val_t p, int32_t cid, bool batch, uint32_t now_ms)
{
	pkt_wps_ev_t *e = ev_new(w, PKT_WPS_EV_POST, now_ms);
	e->flag = batch;
	e->cid = (int32_t)pj_get_i64(p, "cid", cid);
	pj_get_str(p, "fc", e->from, sizeof e->from);
	pj_get_str(p, "p", e->text, sizeof e->text);
	pj_get_str(p, "rfc", e->to, sizeof e->to);
	e->ts = pj_get_i64(p, "ts", 0);
	e->ts2 = pj_get_i64(p, "rts", 0);
	pkt_wps_chan_t *c = chan(w, e->cid);
	if (c != NULL && e->ts > c->lp)
		c->lp = e->ts;
	ev_send(w);
}

static void frame_in(pkt_wps_t *w, const char *s, size_t n, uint32_t now_ms)
{
	pj_val_t o, a, x;
	pj_iter_t it;
	if (!pj_doc(s, n, &o) || pj_type(o) != PJ_OBJ || !pj_get(o, "t", &x)) {
		w->st.bad++;
		return;
	}
	w->st.frames++;
	if (n > w->st.json_max)
		w->st.json_max = (uint16_t)n;
	char t[8];
	pj_str(x, t, sizeof t);
	pkt_wps_ev_t *e;
	if (strcmp(t, "c") == 0) {
		e = ev_new(w, PKT_WPS_EV_CONNECTED, now_ms);
		e->n1 = (int32_t)pj_get_i64(o, "mc", 0);
		e->n2 = (int32_t)pj_get_i64(o, "pc", 0);
		e->flag = pj_get_i64(o, "w", 0) != 0;
		ev_send(w);
		if (w->state == PKT_WPS_HANDSHAKE) {
			set_state(w, PKT_WPS_SYNC, "Catching up");
			if (w->learn_time && !w->ue_sent)
				w->ue_sent = pkt_wps_enquire(w, w->mycall);
		}
	} else if (strcmp(t, "m") == 0) {
		message(w, o, false, now_ms);
	} else if (strcmp(t, "mb") == 0) {
		if (pj_get(o, "m", &a)) {
			pj_iter(a, &it);
			while (pj_next(&it, NULL, &x))
				message(w, x, true, now_ms);
		}
	} else if (strcmp(t, "cp") == 0) {
		post(w, o, -1, false, now_ms);
	} else if (strcmp(t, "cpb") == 0) {
		int32_t cid = (int32_t)pj_get_i64(o, "cid", -1);
		if (pj_get(o, "p", &a)) {
			pj_iter(a, &it);
			while (pj_next(&it, NULL, &x))
				post(w, x, cid, true, now_ms);
		}
	} else if (strcmp(t, "mr") == 0) {
		e = ev_new(w, PKT_WPS_EV_MSG_ACK, now_ms);
		pj_get_str(o, "_id", e->id, sizeof e->id);
		ev_send(w);
	} else if (strcmp(t, "cpr") == 0) {
		e = ev_new(w, PKT_WPS_EV_POST_ACK, now_ms);
		e->ts = pj_get_i64(o, "ts", 0);
		e->ts2 = pj_get_i64(o, "dts", 0);
		ev_send(w);
	} else if (strcmp(t, "o") == 0) {
		// Who's online: this instance's users, then each replication peer's
		int32_t count = 0, i = 0;
		if (pj_get(o, "o", &a)) {
			pj_iter(a, &it);
			while (pj_next(&it, NULL, &x))
				count++;
		}
		if (pj_get(o, "or", &a)) {
			pj_val_t peer, c;
			pj_iter(a, &it);
			while (pj_next(&it, NULL, &peer))
				if (pj_get(peer, "c", &c)) {
					pj_iter_t it2;
					pj_iter(c, &it2);
					while (pj_next(&it2, NULL, &x))
						count++;
				}
		}
		if (count == 0) {
			e = ev_new(w, PKT_WPS_EV_ONLINE, now_ms);
			e->n1 = -1;	// an empty list
			ev_send(w);
		}
		if (pj_get(o, "o", &a)) {
			pj_iter(a, &it);
			while (pj_next(&it, NULL, &x)) {
				e = ev_new(w, PKT_WPS_EV_ONLINE, now_ms);
				pj_str(x, e->from, sizeof e->from);
				e->n1 = i++;
				e->n2 = count;
				ev_send(w);
			}
		}
		if (pj_get(o, "or", &a)) {
			pj_val_t peer, c;
			pj_iter(a, &it);
			while (pj_next(&it, NULL, &peer))
				if (pj_get(peer, "c", &c)) {
					pj_iter_t it2;
					pj_iter(c, &it2);
					while (pj_next(&it2, NULL, &x)) {
						e = ev_new(w, PKT_WPS_EV_ONLINE, now_ms);
						pj_str(x, e->from, sizeof e->from);
						e->flag = true;
						e->n1 = i++;
						e->n2 = count;
						ev_send(w);
					}
				}
		}
	} else if (strcmp(t, "uc") == 0 || strcmp(t, "ud") == 0) {
		e = ev_new(w, t[1] == 'c' ? PKT_WPS_EV_USER_ON : PKT_WPS_EV_USER_OFF, now_ms);
		pj_get_str(o, "c", e->from, sizeof e->from);
		e->flag = pj_get(o, "or", &x);
		ev_send(w);
	} else if (strcmp(t, "chl") == 0) {
		if (pj_get(o, "c", &a)) {
			pj_iter(a, &it);
			while (pj_next(&it, NULL, &x)) {
				e = ev_new(w, PKT_WPS_EV_CHANNEL, now_ms);
				e->cid = (int32_t)pj_get_i64(x, "cid", -1);
				e->n1 = (int32_t)pj_get_i64(x, "cgid", -1);
				pj_get_str(x, "cn", e->name, sizeof e->name);
				pj_get_str(x, "cd", e->text, sizeof e->text);
				ev_send(w);
			}
		}
		e = ev_new(w, PKT_WPS_EV_CHANNELS_DONE, now_ms);
		e->ts = pj_get_i64(o, "ts", 0);
		e->flag = pj_get_i64(o, "u", 1) != 0;	// count only: an update is there
		if (pj_get(o, "c", &a) && e->ts > w->base.lcts)
			w->base.lcts = e->ts;
		ev_send(w);
	} else if (strcmp(t, "pch") == 0) {
		if (pj_get(o, "ch", &a)) {
			pj_iter(a, &it);
			while (pj_next(&it, NULL, &x)) {
				e = ev_new(w, PKT_WPS_EV_PAUSED, now_ms);
				e->cid = (int32_t)pj_get_i64(x, "cid", -1);
				e->n1 = (int32_t)pj_get_i64(x, "pt", 0);
				ev_send(w);
			}
		}
	} else if (strcmp(t, "he") == 0) {
		if (pj_get(o, "h", &a)) {
			pj_iter(a, &it);
			while (pj_next(&it, NULL, &x)) {
				if (pj_type(x) != PJ_OBJ)
					continue;
				e = ev_new(w, PKT_WPS_EV_HAM, now_ms);
				pj_get_str(x, "c", e->from, sizeof e->from);
				pj_get_str(x, "n", e->name, sizeof e->name);
				e->ts = pj_get_i64(x, "ls", 0);
				e->ts2 = pj_get_i64(x, "ts", 0);
				int64_t newest = e->ts > e->ts2 ? e->ts : e->ts2;
				if (newest > w->base.lhts)
					w->base.lhts = newest;
				ev_send(w);
			}
		}
	} else if (strcmp(t, "ue") == 0) {
		e = ev_new(w, PKT_WPS_EV_USER, now_ms);
		pj_get_str(o, "tc", e->from, sizeof e->from);
		e->flag = pj_get_i64(o, "r", 0) != 0;
		pj_get_str(o, "n", e->name, sizeof e->name);
		e->ts = pj_get_i64(o, "ls", 0);
		bool mine = e->flag && strcmp(e->from, w->mycall) == 0 && w->ue_sent;
		int64_t ls = e->ts;
		ev_send(w);
		if (mine && ls > 0) {
			// Our own last seen: WPS's time of this connect, which it set as it took our connect object
			w->ue_sent = false;
			e = ev_new(w, PKT_WPS_EV_TIME, w->c_ms);
			e->ts = ls;
			ev_send(w);
		}
	} else if (strcmp(t, "cs") == 0) {
		e = ev_new(w, PKT_WPS_EV_SUBSCRIBED, now_ms);
		e->cid = (int32_t)pj_get_i64(o, "cid", -1);
		e->flag = pj_get_i64(o, "s", 0) != 0;
		e->n1 = (int32_t)pj_get_i64(o, "pc", 0);
		if (e->flag && chan(w, e->cid) == NULL && w->base.nch < PKT_WPS_CHANNELS) {
			w->base.ch[w->base.nch].cid = e->cid;
			w->base.nch++;
		}
		ev_send(w);
	} else if (strcmp(t, "z") == 0) {
		e = ev_new(w, PKT_WPS_EV_ERROR, now_ms);
		e->n1 = (int32_t)pj_get_i64(o, "l", 0);
		pj_get_str(o, "d", e->text, sizeof e->text);
		ev_send(w);
	}
	// k (the keep-alive's echo), u (deprecated by he), the emoji and edit batches, a, s: nothing yet
}

// One complete line
static void line_in(pkt_wps_t *w, uint32_t now_ms)
{
	size_t n = w->len;
	w->len = 0;
	if (n == 0)
		return;
	if (n > w->st.line_max)
		w->st.line_max = (uint16_t)n;
	bool framed = w->line[0] == '{' || delim(w->line, n) != 0;
	if (!framed) {
		// Text: the node's (its CTEXT, prompt, "*** Connected to WPS"), or WPS's answer to a non-JSON login
		if (w->state == PKT_WPS_NODE && w->hop_wait) {
			// A command that connects onward: the node says why it couldn't (first: "DISCONNECTED" holds
			// "CONNECTED"), or that it connected. BPQ's and the pico-node's words
			static const char *const fail[] = { "Failure", "failure", "Busy", "busy", "refused", "Sorry", "Invalid",
							    "Unknown", "Error", "Not found", "No answer", "aborted",
							    "Disconnected", "DISCONNECTED", "this node" };
			for (size_t k = 0; k < sizeof fail / sizeof fail[0]; k++) {
				size_t m = strlen(fail[k]);
				for (size_t i = 0; i + m <= n; i++)
					if (memcmp(w->line + i, fail[k], m) == 0) {
						char why[sizeof w->status];
						size_t c = n < sizeof why - 1 ? n : sizeof why - 1;
						memcpy(why, w->line, c);
						why[c] = 0;
						w->ops->disconnect(w->ctx);
						set_state(w, PKT_WPS_FAILED, why);
						return;
					}
			}
			for (size_t i = 0; i + 9 <= n; i++)
				if (memcmp(w->line + i, "Connected", 9) == 0 || memcmp(w->line + i, "CONNECTED", 9) == 0) {
					w->hop_wait = false;
					w->deadline = now_ms + NODE_MAX_MS;	// the next node's text, then the next command
					set_state(w, PKT_WPS_NODE, "At the node");
					return;
				}
		} else if (w->state == PKT_WPS_APP) {
			for (size_t i = 0; i + 9 <= n; i++)
				if (memcmp(w->line + i, "Connected", 9) == 0 || memcmp(w->line + i, "CONNECTED", 9) == 0) {
					w->deadline = now_ms + 300u;	// WPS has our callsign now: the connect object shortly
					break;
				}
		} else if (w->state == PKT_WPS_HANDSHAKE) {
			memset(w->status, 0, sizeof w->status);
			memcpy(w->status, w->line, n < sizeof w->status - 1 ? n : sizeof w->status - 1);
		}
		return;
	}
	const char *json;
	size_t jn;
	bool z = w->line[0] != '{';
	if (!pkt_wps_unframe(w->line, n, w->json, w->json_cap, &json, &jn)) {
		w->st.bad++;
		return;
	}
	w->st.compressed += z;
	frame_in(w, json, jn, now_ms);
}

void pkt_wps_rx(pkt_wps_t *w, const uint8_t *data, size_t n, uint32_t now_ms)
{
	if (w->state == PKT_WPS_IDLE || w->state == PKT_WPS_FAILED || w->line == NULL)
		return;
	w->last_rx = now_ms;
	for (size_t i = 0; i < n; i++) {
		uint8_t c = data[i];
		if (c == '\r' || c == '\n') {
			if (w->discard) {
				w->discard = false;
				w->len = 0;
				continue;
			}
			line_in(w, now_ms);
			continue;
		}
		if (w->discard)
			continue;
		if (w->len >= w->line_cap) {	// too long to hold: dropped whole, never half-parsed
			w->discard = true;
			w->st.oversize++;
			continue;
		}
		w->line[w->len++] = c;
	}
}

void pkt_wps_poll(pkt_wps_t *w, bool connected, uint32_t now_ms)
{
	switch (w->state) {
	case PKT_WPS_CONNECTING:
		if (connected) {
			w->last_rx = now_ms;
			if (w->app[0]) {
				w->deadline = now_ms + NODE_MAX_MS;
				set_state(w, PKT_WPS_NODE, "At the node");
			} else {
				w->deadline = now_ms + APP_SETTLE_MS;
				set_state(w, PKT_WPS_APP, "Starting WPS");
			}
		} else if ((int32_t)(now_ms - w->deadline) >= 0) {
			w->ops->disconnect(w->ctx);
			set_state(w, PKT_WPS_FAILED, "No answer");
		}
		return;
	case PKT_WPS_CLOSING:
		if (!connected || (int32_t)(now_ms - w->deadline) >= 0)
			set_state(w, PKT_WPS_IDLE, "Left");
		return;
	case PKT_WPS_IDLE:
	case PKT_WPS_FAILED:
		return;
	default:
		break;
	}
	if (!connected) {
		set_state(w, PKT_WPS_FAILED, "Link closed");
		return;
	}
	switch (w->state) {
	case PKT_WPS_NODE:
		if (w->hop_wait) {
			if ((int32_t)(now_ms - w->deadline) >= 0) {
				w->ops->disconnect(w->ctx);
				set_state(w, PKT_WPS_FAILED, "No answer from the next node");
			}
			break;
		}
		if ((int32_t)(now_ms - w->last_rx) >= (int32_t)NODE_QUIET_MS || (int32_t)(now_ms - w->deadline) >= 0) {
			// The next of app's commands ("C SIPBPQ;WPS": one at each node's prompt)
			uint8_t cmd[sizeof w->app + 1];
			const char *c = w->app + w->app_at, *e = strchr(c, ';');
			size_t k = e != NULL ? (size_t)(e - c) : strlen(c);
			memcpy(cmd, c, k);
			cmd[k] = '\r';
			if (w->ops->send(cmd, k + 1u, w->ctx)) {
				if (e != NULL && e[1]) {
					w->app_at = (uint8_t)(e + 1 - w->app);
					w->hop_wait = true;
					w->deadline = now_ms + HOP_MS;
					set_state(w, PKT_WPS_NODE, "Via the node");
				} else {
					w->deadline = now_ms + APP_MS;
					set_state(w, PKT_WPS_APP, "Starting WPS");
				}
			}
		}
		break;
	case PKT_WPS_APP:
		if ((int32_t)(now_ms - w->deadline) >= 0)
			send_connect(w, now_ms);
		break;
	case PKT_WPS_HANDSHAKE:
		if ((int32_t)(now_ms - w->deadline) >= 0) {
			w->ops->disconnect(w->ctx);
			set_state(w, PKT_WPS_FAILED, w->status[0] && strcmp(w->status, "Logging in") != 0 ? w->status : "No answer from WPS");
		}
		break;
	case PKT_WPS_SYNC:
		if ((int32_t)(now_ms - w->last_rx) >= (int32_t)SYNC_QUIET_MS) {
			ev_new(w, PKT_WPS_EV_SYNCED, now_ms);
			ev_send(w);
			set_state(w, PKT_WPS_LIVE, "Online");
		}
		break;
	default:
		break;
	}
}
