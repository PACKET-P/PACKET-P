// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// WhatsPac chats (pkt_wpschat.h)
#include "pkt_wpschat.h"

#include <string.h>

#include "pkt_emoji.h"

// --- small helpers ---

static void copy_text(char *dst, size_t cap, const char *src)
{
	size_t n = strlen(src);
	if (n >= cap) {
		n = cap - 1u;
		while (n > 0 && ((unsigned char)src[n] & 0xC0u) == 0x80u)
			n--;	// not into a UTF-8 character
	}
	memcpy(dst, src, n);
	dst[n] = 0;
}

static bool same_call(const char *a, const char *b)
{
	for (; *a && *b; a++, b++) {
		char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a;
		char y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;
		if (x != y)
			return false;
	}
	return *a == *b;
}

static void changed(pkt_wchat_t *w) { w->changes++; }

// --- chats ---

uint8_t pkt_wchat_find_channel(const pkt_wchat_t *w, int32_t cid)
{
	for (uint8_t i = 0; i < PKT_WCHAT_CHATS; i++)
		if (w->chat[i].kind == PKT_WCHAT_CHANNEL && w->chat[i].cid == cid)
			return i;
	return PKT_WCHAT_NONE;
}

static const char *dir_name(const pkt_wchat_t *w, int32_t cid)
{
	for (uint8_t i = 0; i < w->ndir; i++)
		if (w->dir[i].cid == cid)
			return w->dir[i].name;
	return "";
}

// A free slot; full: the correspondent heard from longest ago gives way (its history with it)
static uint8_t free_slot(pkt_wchat_t *w)
{
	uint8_t old = PKT_WCHAT_NONE;
	for (uint8_t i = 0; i < PKT_WCHAT_CHATS; i++) {
		if (w->chat[i].kind == 0)
			return i;
		if (w->chat[i].kind == PKT_WCHAT_DM && (old == PKT_WCHAT_NONE || w->chat[i].last_ms < w->chat[old].last_ms))
			old = i;
	}
	if (old != PKT_WCHAT_NONE) {
		for (uint8_t k = 0; k < PKT_WCHAT_HIST; k++)
			if (w->hist[k].chat == old)
				w->hist[k].chat = PKT_WCHAT_NONE;
		memset(&w->chat[old], 0, sizeof w->chat[old]);
	}
	return old;
}

static uint8_t channel_chat(pkt_wchat_t *w, int32_t cid)
{
	uint8_t i = pkt_wchat_find_channel(w, cid);
	if (i != PKT_WCHAT_NONE)
		return i;
	i = free_slot(w);
	if (i == PKT_WCHAT_NONE)
		return i;
	w->chat[i].kind = PKT_WCHAT_CHANNEL;
	w->chat[i].cid = cid;
	copy_text(w->chat[i].name, sizeof w->chat[i].name, dir_name(w, cid));
	return i;
}

static const char *name_of(const pkt_wchat_t *w, const char *call)
{
	for (uint8_t i = 0; i < w->nnames; i++)
		if (same_call(w->names[i].call, call))
			return w->names[i].name;
	return "";
}

static void name_keep(pkt_wchat_t *w, const char *call, const char *name)
{
	uint8_t i = 0;
	while (i < w->nnames && !same_call(w->names[i].call, call))
		i++;
	if (i == w->nnames) {
		if (w->nnames < PKT_WCHAT_NAMES) {
			i = w->nnames++;
		} else {
			i = w->names_at;
			w->names_at = (uint8_t)((w->names_at + 1u) % PKT_WCHAT_NAMES);
		}
		copy_text(w->names[i].call, sizeof w->names[i].call, call);
	}
	copy_text(w->names[i].name, sizeof w->names[i].name, name);
}

uint8_t pkt_wchat_dm(pkt_wchat_t *w, const char *call)
{
	for (uint8_t i = 0; i < PKT_WCHAT_CHATS; i++)
		if (w->chat[i].kind == PKT_WCHAT_DM && same_call(w->chat[i].call, call))
			return i;
	uint8_t i = free_slot(w);
	if (i == PKT_WCHAT_NONE)
		return i;
	w->chat[i].kind = PKT_WCHAT_DM;
	copy_text(w->chat[i].call, sizeof w->chat[i].call, call);
	copy_text(w->chat[i].name, sizeof w->chat[i].name, name_of(w, call));	// WPS may have named them before
	for (char *p = w->chat[i].call; *p; p++)
		if (*p >= 'a' && *p <= 'z')
			*p = (char)(*p - 32);
	changed(w);
	return i;
}

static void drop_chat(pkt_wchat_t *w, uint8_t i)
{
	for (uint8_t k = 0; k < PKT_WCHAT_HIST; k++)
		if (w->hist[k].chat == i)
			w->hist[k].chat = PKT_WCHAT_NONE;
	memset(&w->chat[i], 0, sizeof w->chat[i]);
}

// Where a channel sits in the subscription order (the baseline's), the end when it isn't there
static uint8_t sub_pos(const pkt_wchat_t *w, int32_t cid)
{
	for (uint8_t k = 0; k < w->wps.base.nch; k++)
		if (w->wps.base.ch[k].cid == cid)
			return k;
	return PKT_WPS_CHANNELS;
}

uint8_t pkt_wchat_order(const pkt_wchat_t *w, uint8_t order[PKT_WCHAT_CHATS])
{
	uint8_t n = 0;
	for (uint8_t pos = 0; pos <= PKT_WPS_CHANNELS; pos++)
		for (uint8_t i = 0; i < PKT_WCHAT_CHATS; i++)
			if (w->chat[i].kind == PKT_WCHAT_CHANNEL && sub_pos(w, w->chat[i].cid) == pos)
				order[n++] = i;
	uint8_t first_dm = n;
	for (uint8_t i = 0; i < PKT_WCHAT_CHATS; i++) {
		if (w->chat[i].kind != PKT_WCHAT_DM)
			continue;
		uint8_t at = n++;	// insertion, newest first
		while (at > first_dm && w->chat[order[at - 1u]].last_ms < w->chat[i].last_ms) {
			order[at] = order[at - 1u];
			at--;
		}
		order[at] = i;
	}
	return n;
}

void pkt_wchat_read(pkt_wchat_t *w, uint8_t chat)
{
	if (chat < PKT_WCHAT_CHATS && w->chat[chat].unread) {
		w->chat[chat].unread = 0;
		changed(w);
	}
}

uint16_t pkt_wchat_unread(const pkt_wchat_t *w)
{
	uint16_t n = 0;
	for (uint8_t i = 0; i < PKT_WCHAT_CHATS; i++)
		n = (uint16_t)(n + w->chat[i].unread);
	return n;
}

// --- history ---

static pkt_wchat_msg_t *find_msg(pkt_wchat_t *w, uint8_t chat, int64_t ts_ms, const char *from)
{
	for (uint8_t k = 0; k < w->hcount; k++) {
		pkt_wchat_msg_t *m = &w->hist[(w->hhead + k) % PKT_WCHAT_HIST];
		if (m->chat == chat && m->ts_ms == ts_ms && same_call(m->from, from))
			return m;
	}
	return NULL;
}

static pkt_wchat_msg_t *add_msg(pkt_wchat_t *w, uint8_t chat, int64_t ts_ms, const char *from, const char *text,
				uint8_t flags)
{
	uint8_t at;
	if (w->hcount < PKT_WCHAT_HIST) {
		at = (uint8_t)((w->hhead + w->hcount) % PKT_WCHAT_HIST);
		w->hcount++;
	} else {
		at = w->hhead;	// the oldest goes
		w->hhead = (uint8_t)((w->hhead + 1u) % PKT_WCHAT_HIST);
	}
	pkt_wchat_msg_t *m = &w->hist[at];
	m->chat = chat;
	m->flags = flags;
	m->ts_ms = ts_ms;
	copy_text(m->from, sizeof m->from, from);
	copy_text(m->text, sizeof m->text, text);
	if (w->chat[chat].last_ms < ts_ms)
		w->chat[chat].last_ms = ts_ms;
	changed(w);
	return m;
}

uint8_t pkt_wchat_history(const pkt_wchat_t *w, uint8_t chat, const pkt_wchat_msg_t **out, uint8_t max)
{
	// The chat's messages in time order (one that came late goes where its stamp puts it; the same stamp: the order
	// they came), the newest max of them. Senders' clocks differ, so a message goes before another only when its stamp
	// is more than PKT_WCHAT_LEEWAY_MS earlier; within that the order they came stays
	static const pkt_wchat_msg_t *all[PKT_WCHAT_HIST];	// off the stack: the radio's UI task runs this
	uint8_t total = 0;
	for (uint8_t k = 0; k < w->hcount; k++) {
		const pkt_wchat_msg_t *m = &w->hist[(w->hhead + k) % PKT_WCHAT_HIST];
		if (m->chat != chat)
			continue;
		uint8_t at = total++;
		while (at > 0 && all[at - 1u]->ts_ms - m->ts_ms > PKT_WCHAT_LEEWAY_MS) {
			all[at] = all[at - 1u];
			at--;
		}
		all[at] = m;
	}
	uint8_t skip = total > max ? (uint8_t)(total - max) : 0;
	for (uint8_t k = skip; k < total; k++)
		out[k - skip] = all[k];
	return (uint8_t)(total - skip);
}

// A message or post in: the history (once: our own come back in batches), the unread count, a live one notified
static void incoming(pkt_wchat_t *w, uint8_t chat, int64_t ts_ms, const char *from, const char *text, bool batch)
{
	if (chat == PKT_WCHAT_NONE)
		return;
	bool ours = same_call(from, w->wps.mycall);
	pkt_wchat_msg_t *m = find_msg(w, chat, ts_ms, from);
	if (m != NULL) {
		if (ours)
			m->flags |= PKT_WCHAT_ACKED;	// WPS has it, as it sent it back
		return;
	}
	bool late = !batch && ts_ms + PKT_WCHAT_LEEWAY_MS < w->chat[chat].last_ms;	// before add_msg moves last_ms; clocks differ
	static char shown[PKT_WCHAT_TEXT];	// off the stack: the radio's UI task runs this (one at a time)
	(void)pkt_emoji_to_text(text, shown, sizeof shown);	// emoji as emoticons: the font has none
	m = add_msg(w, chat, ts_ms, from, shown,
		    (uint8_t)((ours ? PKT_WCHAT_OURS | PKT_WCHAT_ACKED : 0) | (batch ? PKT_WCHAT_BATCH : 0) |
			      (late ? PKT_WCHAT_LATE : 0)));
	if (!ours) {
		w->chat[chat].unread++;
		if (!batch && w->ops->notify)
			w->ops->notify(&w->chat[chat], m, w->ctx);
	}
}

static void acked(pkt_wchat_t *w, int64_t ts_ms)
{
	for (uint8_t k = 0; k < w->hcount; k++) {
		pkt_wchat_msg_t *m = &w->hist[(w->hhead + k) % PKT_WCHAT_HIST];
		if ((m->flags & PKT_WCHAT_OURS) && m->ts_ms == ts_ms && !(m->flags & PKT_WCHAT_ACKED)) {
			m->flags |= PKT_WCHAT_ACKED;
			changed(w);
			return;
		}
	}
}

// --- online ---

static void online_set(pkt_wchat_t *w, const char *call, bool on)
{
	uint8_t i = 0;
	while (i < w->nonline && !same_call(w->online[i], call))
		i++;
	if (on && i == w->nonline && w->nonline < PKT_WCHAT_ONLINE)
		copy_text(w->online[w->nonline++], PKT_WPS_CALL, call);
	else if (!on && i < w->nonline) {
		memmove(w->online[i], w->online[i + 1u], (size_t)(w->nonline - i - 1u) * PKT_WPS_CALL);
		w->nonline--;
	}
	changed(w);
}

// --- the session's events ---

static void ev(const pkt_wps_ev_t *e, void *ctx)
{
	pkt_wchat_t *w = ctx;
	switch (e->type) {
	case PKT_WPS_EV_MESSAGE: {
		const char *peer = same_call(e->from, w->wps.mycall) ? e->to : e->from;
		incoming(w, pkt_wchat_dm(w, peer), e->ts * 1000, e->from, e->text, e->flag);
		w->base_dirty = true;
		break;
	}
	case PKT_WPS_EV_POST:
		incoming(w, channel_chat(w, e->cid), e->ts, e->from, e->text, e->flag);
		w->base_dirty = true;
		break;
	case PKT_WPS_EV_MSG_ACK: {
		int64_t ts = 0;	// WPS's _id: "{ts}-{fc}"
		for (const char *p = e->id; *p >= '0' && *p <= '9'; p++)
			ts = ts * 10 + (*p - '0');
		acked(w, ts * 1000);
		break;
	}
	case PKT_WPS_EV_POST_ACK:
		acked(w, e->ts);
		break;
	case PKT_WPS_EV_ONLINE:
		if (e->n1 == 0)
			w->nonline = 0;
		if (e->from[0])
			online_set(w, e->from, true);
		break;
	case PKT_WPS_EV_USER_ON:
	case PKT_WPS_EV_USER_OFF:
		online_set(w, e->from, e->type == PKT_WPS_EV_USER_ON);
		break;
	case PKT_WPS_EV_CHANNEL: {
		uint8_t k = 0;
		while (k < w->ndir && w->dir[k].cid != e->cid)
			k++;
		if (k == w->ndir && w->ndir < PKT_WCHAT_DIR)
			w->ndir++;
		if (k < w->ndir) {
			w->dir[k].cid = e->cid;
			copy_text(w->dir[k].name, sizeof w->dir[k].name, e->name);
		}
		uint8_t c = pkt_wchat_find_channel(w, e->cid);
		if (c != PKT_WCHAT_NONE)
			copy_text(w->chat[c].name, sizeof w->chat[c].name, e->name);
		changed(w);
		break;
	}
	case PKT_WPS_EV_CHANNELS_DONE:
		w->base_dirty = true;	// the list's timestamp (lcts), so the next connect doesn't fetch it again
		break;
	case PKT_WPS_EV_HAM:
	case PKT_WPS_EV_USER:
		if (e->name[0] && (e->type == PKT_WPS_EV_HAM || e->flag))
			name_keep(w, e->from, e->name);
		for (uint8_t i = 0; i < PKT_WCHAT_CHATS; i++)
			if (w->chat[i].kind == PKT_WCHAT_DM && same_call(w->chat[i].call, e->from) && e->name[0])
				copy_text(w->chat[i].name, sizeof w->chat[i].name, e->name);
		w->base_dirty = true;
		changed(w);
		break;
	case PKT_WPS_EV_SUBSCRIBED:
		if (e->flag) {
			(void)channel_chat(w, e->cid);
		} else {
			uint8_t c = pkt_wchat_find_channel(w, e->cid);
			if (c != PKT_WCHAT_NONE)
				drop_chat(w, c);
			pkt_wps_base_t *b = &w->wps.base;
			for (uint8_t k = 0; k < b->nch; k++) {
				if (b->ch[k].cid == e->cid) {
					memmove(&b->ch[k], &b->ch[k + 1u], (size_t)(b->nch - k - 1u) * sizeof b->ch[0]);
					b->nch--;
					break;
				}
			}
		}
		w->base_dirty = true;
		changed(w);
		break;
	case PKT_WPS_EV_TIME:
		if (w->ops->set_time)
			w->ops->set_time(e->ts, e->at_ms, w->ctx);
		break;
	default:
		changed(w);
		break;
	}
}

static bool l_connect(const char *target, void *ctx)
{
	pkt_wchat_t *w = ctx;
	return w->ops->connect(target, w->ctx);
}

static void l_disconnect(void *ctx)
{
	pkt_wchat_t *w = ctx;
	w->ops->disconnect(w->ctx);
}

static bool l_send(const uint8_t *data, size_t n, void *ctx)
{
	pkt_wchat_t *w = ctx;
	return w->ops->send(data, n, w->ctx);
}

static const pkt_wps_ops_t wps_ops = { l_connect, l_disconnect, l_send, ev };

// --- the session ---

void pkt_wchat_init(pkt_wchat_t *w, const pkt_wchat_ops_t *ops, void *ctx)
{
	memset(w, 0, sizeof(*w));
	w->ops = ops;
	w->ctx = ctx;
	for (uint8_t k = 0; k < PKT_WCHAT_HIST; k++)
		w->hist[k].chat = PKT_WCHAT_NONE;
	pkt_wps_init(&w->wps, &wps_ops, w);
	w->wps.learn_time = true;
}

static void save(pkt_wchat_t *w, uint32_t now_ms)
{
	if (w->base_dirty && w->ops->save) {
		w->ops->save(&w->wps.base, w->ctx);
		w->base_dirty = false;
		w->base_saved = now_ms != 0 ? now_ms : 1u;
	}
}

bool pkt_wchat_open(pkt_wchat_t *w, const char *target, const char *app, const char *mycall, const char *name,
		    const pkt_wps_base_t *base, uint32_t now_ms)
{
	if (!pkt_wps_open(&w->wps, target, app, mycall, name, base, now_ms))
		return false;
	if (w->ndir == 0)
		w->wps.base.lcts = 0;	// no names to go with the kept stamp: WPS sends the list (the login goes once connected)
	for (uint8_t k = 0; k < w->wps.base.nch; k++)
		(void)channel_chat(w, w->wps.base.ch[k].cid);
	w->nonline = 0;
	w->last_tx = now_ms;
	w->base_dirty = false;
	changed(w);
	return true;
}

void pkt_wchat_close(pkt_wchat_t *w, uint32_t now_ms)
{
	save(w, now_ms);
	pkt_wps_close(&w->wps, now_ms);
	changed(w);
}

void pkt_wchat_rx(pkt_wchat_t *w, const uint8_t *data, size_t n, uint32_t now_ms)
{
	pkt_wps_rx(&w->wps, data, n, now_ms);
}

void pkt_wchat_poll(pkt_wchat_t *w, bool connected, uint32_t now_ms)
{
	bool was = pkt_wchat_open_now(w);
	pkt_wps_poll(&w->wps, connected, now_ms);
	if (w->wps.changes != w->wps_seen) {
		w->wps_seen = w->wps.changes;
		changed(w);
	}
	if (was && !pkt_wchat_open_now(w))
		save(w, now_ms);	// the session ended (the link went): keep what it learned
	else if (w->base_dirty && (w->base_saved == 0 || now_ms - w->base_saved >= PKT_WCHAT_SAVE_MS))
		save(w, now_ms);
	if (w->keepalive_ms && pkt_wchat_ready(w) && now_ms - w->last_tx >= w->keepalive_ms) {
		if (pkt_wps_keepalive(&w->wps))
			w->last_tx = now_ms;
	}
}

bool pkt_wchat_send(pkt_wchat_t *w, uint8_t chat, const char *text, uint32_t now_ms)
{
	if (chat >= PKT_WCHAT_CHATS || w->chat[chat].kind == 0 || !pkt_wchat_ready(w) || text[0] == 0)
		return false;
	uint64_t now = w->ops->now_ms ? w->ops->now_ms(w->ctx) : 0;
	if (now == 0)
		return false;	// no time: WPS orders by the sender's stamp, so none rather than a wrong one
	pkt_wchat_chat_t *c = &w->chat[chat];
	static char sent[PKT_WPS_TEXT * 2];	// off the stack, as shown in incoming()
	(void)pkt_emoji_from_text(text, sent, sizeof sent);	// typed emoticons go as emoji (we keep what was typed)
	int64_t ts_ms;
	bool ok;
	if (c->kind == PKT_WCHAT_DM) {
		int64_t s = (int64_t)(now / 1000u);
		ok = pkt_wps_message(&w->wps, c->call, sent, s, NULL);
		ts_ms = s * 1000;
	} else {
		ts_ms = (int64_t)now;
		ok = pkt_wps_post(&w->wps, c->cid, sent, ts_ms, 0, NULL);
	}
	if (!ok)
		return false;
	w->last_tx = now_ms;
	(void)add_msg(w, chat, ts_ms, w->wps.mycall, text, PKT_WCHAT_OURS);
	return true;
}

bool pkt_wchat_subscribe(pkt_wchat_t *w, int32_t cid, bool on, int32_t fetch, uint32_t now_ms)
{
	if (!pkt_wchat_ready(w))
		return false;
	uint8_t c = pkt_wchat_find_channel(w, cid);
	int64_t last = 0;
	if (c != PKT_WCHAT_NONE)
		last = w->chat[c].last_ms;
	if (!pkt_wps_subscribe(&w->wps, cid, on, last))
		return false;
	if (on && fetch > 0)
		(void)pkt_wps_fetch_posts(&w->wps, cid, fetch);
	w->last_tx = now_ms;
	return true;
}
