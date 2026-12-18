// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The TNC2-like terminal (src/pkt/pkt_term.c) against a fake link and parameter store
#include <stdio.h>
#include <string.h>

#include "pkt_term.h"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char outbuf[8192];
static size_t outn;
static char target[64], sent[256], setname[16], setval[32];
static size_t sentn;
static bool up, left, left_kiss, disc;

static void w(const char *s, size_t n, void *c)
{
	(void)c;
	if (outn + n < sizeof outbuf) {
		memcpy(outbuf + outn, s, n);
		outn += n;
		outbuf[outn] = 0;
	}
}
static bool con(const char *tg, void *c) { (void)c; snprintf(target, sizeof target, "%s", tg); return true; }
static void dis(void *c) { (void)c; disc = true; }
static bool snd(const uint8_t *d, size_t n, void *c)
{
	(void)c;
	if (sentn + n < sizeof sent) {
		memcpy(sent + sentn, d, n);
		sentn += n;
		sent[sentn] = 0;
	}
	return true;
}
static bool isup(void *c) { (void)c; return up; }
static bool get(const char *name, char *o, size_t max, void *c)
{
	(void)c;
	snprintf(o, max, "%s", strcmp(name, "MYCALL") == 0 ? "G0ABC-7" : strcmp(name, setname) == 0 ? setval : "1");
	return true;
}
static bool set(const char *name, const char *v, void *c)
{
	(void)c;
	if (strcmp(name, "MYCALL") == 0 && strcmp(v, "NOCALL-99") == 0)
		return false;
	snprintf(setname, sizeof setname, "%s", name);
	snprintf(setval, sizeof setval, "%s", v);
	return true;
}
static void lv(bool kiss, void *c) { (void)c; left = true; left_kiss = kiss; }
static int chatted;
static bool cht(uint8_t src, void *c) { (void)c; chatted = src; return true; }
static const char *holder;	// the radio's own client holding the link (busy), NULL none
static const char *bsy(void *c) { (void)c; return up ? holder : NULL; }
static const pkt_term_ops_t ops = { w, con, dis, snd, isup, get, set, lv, NULL, NULL };
static const pkt_term_ops_t ops_chat = { w, con, dis, snd, isup, get, set, lv, cht, NULL };
static const pkt_term_ops_t ops_busy = { w, con, dis, snd, isup, get, set, lv, cht, bsy };

static void type(pkt_term_t *t, const char *s)
{
	pkt_term_input(t, (const uint8_t *)s, strlen(s));
}

int main(void)
{
	pkt_term_t t;
	pkt_term_init(&t, &ops, NULL);
	type(&t, "help\r");
	CHECK(outn == 0, "closed: typing does nothing");
	type(&t, "\x03");
	CHECK(t.open && strstr(outbuf, "cmd:") != NULL, "Ctrl-C opens it at the prompt");
	outn = 0;
	type(&t, "help\r");
	CHECK(strstr(outbuf, "Connect CALL") != NULL, "HELP");
	type(&t, "c gb7pkt v digi-1\r");
	CHECK(strcmp(target, "GB7PKT DIGI-1") == 0, "connect target '%s'", target);
	up = true;
	pkt_term_poll(&t);
	CHECK(t.converse, "connected: converse mode");
	type(&t, "hello node\r");
	CHECK(strcmp(sent, "hello node\r") == 0, "a converse line goes to the link ('%s')", sent);
	outn = 0;
	pkt_term_link_data(&t, (const uint8_t *)"line one\rline two", 17);
	CHECK(strstr(outbuf, "line one\r\nline two") != NULL, "link data, CR as CR LF");
	type(&t, "\x03");
	CHECK(!t.converse && strstr(outbuf, "cmd:") != NULL, "Ctrl-C: back to the prompt");
	type(&t, "k\r");
	CHECK(t.converse, "K: converse again");
	type(&t, "\x03" "d\r");
	CHECK(disc, "D disconnects");
	up = false;
	outn = 0;
	pkt_term_poll(&t);
	CHECK(!t.converse && strstr(outbuf, "cmd:") != NULL, "disconnected: the prompt");
	outn = 0;
	type(&t, "txdelay 20\r");
	CHECK(setname[0] == 0 && strstr(outbuf, "?Set in Settings > Packet"), "TXDELAY is read only (%s)", setname);
	outn = 0;
	type(&t, "txd\r");
	CHECK(strstr(outbuf, "TXDELAY ") != NULL, "TXDELAY shows ('%s')", outbuf);
	outn = 0;
	type(&t, "mon on\r");
	CHECK(strcmp(setname, "MONITOR") == 0 && strcmp(setval, "ON") == 0, "MON ON (%s %s)", setname, setval);
	outn = 0;
	type(&t, "mode gfsk\r");
	CHECK(strcmp(setname, "MONITOR") == 0 && strstr(outbuf, "?Set in Settings > Packet"), "MODE is read only");
	outn = 0;
	type(&t, "my nocall-99\r");
	CHECK(strstr(outbuf, "?Bad value") != NULL, "a refused value");
	CHECK(pkt_term_param("maxf") != NULL && strcmp(pkt_term_param("maxf"), "MAXFRAME") == 0 && pkt_term_param("x") == NULL,
	      "pkt_term_param");
	outn = 0;
	type(&t, "my\r");
	CHECK(strstr(outbuf, "MYCALL G0ABC-7") != NULL, "MYCALL shows ('%s')", outbuf);
	outn = 0;
	type(&t, "frobnicate\r");
	CHECK(strstr(outbuf, "?EH") != NULL, "unknown command");
	outn = 0;
	type(&t, "frames\r");
	CHECK(strstr(outbuf, "?No Frames in this build") != NULL && t.open, "FRAMES without a chat client");
	outn = 0;
	type(&t, "chat\r");
	CHECK(strstr(outbuf, "?EH") != NULL, "CHAT isn't a command");
	{
		pkt_term_t tc;
		pkt_term_init(&tc, &ops_chat, NULL);
		type(&tc, "\x03");
		outn = 0;
		type(&tc, "frames\r");
		CHECK(chatted == PKT_TERM_CHAT_WPS && strstr(outbuf, "cmd:") == NULL,
		      "FRAMES hands the port over, no prompt after it ('%s')", outbuf);
		chatted = 0;
		pkt_term_open(&tc);
		type(&tc, "wps\r");
		CHECK(chatted == PKT_TERM_CHAT_WPS, "WPS too");
		chatted = 0;
		pkt_term_open(&tc);	// the client quit
		type(&tc, "aprsc\r");
		CHECK(chatted == PKT_TERM_CHAT_APRS, "APRSCHAT (abbreviated): APRS Chat's client");
		outn = 0;
		type(&tc, "disp\r");
		CHECK(strstr(outbuf, "cmd:") != NULL, "the prompt again after the next command");
	}
	{
		// The radio's Frames session holds the link (video bug, 2026-12-12): the terminal at its prompt stays there,
		// FRAMES opens the chat client on that session, and nothing typed reaches the link
		pkt_term_t tb;
		pkt_term_init(&tb, &ops_busy, NULL);
		type(&tb, "\x03");
		holder = "Frames";
		up = true;
		sentn = 0;
		sent[0] = 0;
		outn = 0;
		pkt_term_poll(&tb);
		CHECK(!tb.converse && outn == 0, "a Frames link: no converse, nothing shown ('%s')", outbuf);
		chatted = 0;
		type(&tb, "frames\r");
		CHECK(chatted == PKT_TERM_CHAT_WPS && sentn == 0, "FRAMES opens the chat client, nothing sent ('%s')", sent);
		pkt_term_open(&tb);
		outn = 0;
		target[0] = 0;
		disc = false;
		type(&tb, "c gb7xyz\rd\rk\r");
		CHECK(target[0] == 0 && !disc && !tb.converse && sentn == 0, "Connect, Disconnect, Converse refused");
		CHECK(strstr(outbuf, "?Link in use by Frames") != NULL, "and say why ('%s')", outbuf);
		outn = 0;
		type(&tb, "disp\r");
		CHECK(strstr(outbuf, "Link: in use by Frames") != NULL, "DISPLAY says who has the link");
		up = false;	// the session ends: no prompt again, as the terminal never had the link
		outn = 0;
		pkt_term_poll(&tb);
		CHECK(outn == 0, "its end shows nothing ('%s')", outbuf);
		holder = NULL;	// then a link of the terminal's own: converse as before
		type(&tb, "c gb7pkt\r");
		up = true;
		pkt_term_poll(&tb);
		CHECK(strcmp(target, "GB7PKT") == 0 && tb.converse, "the terminal's own link: converse");
		up = false;
		pkt_term_poll(&tb);
	}
	outn = 0;
	type(&t, "dsp\b\bisp\r");
	CHECK(strstr(outbuf, "Link: disconnected") != NULL, "backspace edits the line (DISPLAY)");
	type(&t, "c\r");
	CHECK(strstr(outbuf, "?Connect to whom") != NULL, "connect without a callsign");
	type(&t, "kiss on\r");
	CHECK(left && left_kiss && !t.open, "KISS ON leaves");
	// One whole line (the radio's Terminal): no echo, no prompt, the terminal closed
	outn = 0;
	pkt_term_command(&t, "  c gb7pkt v digi-1\r");
	CHECK(strcmp(target, "GB7PKT DIGI-1") == 0 && outn == 0, "a command line connects ('%s', %u out)", target,
	      (unsigned)outn);
	outn = 0;
	pkt_term_command(&t, "disp");
	CHECK(strstr(outbuf, "MYCALL G0ABC-7\r\n") != NULL && strstr(outbuf, "cmd:") == NULL, "DISPLAY, no prompt");
	{
		// ECHO: on as init leaves it; OFF for an app that shows its own lines (no characters or rubouts sent back,
		// the line's end and the replies still are)
		pkt_term_t te;
		pkt_term_init(&te, &ops, NULL);
		type(&te, "\x03");
		outn = 0;
		type(&te, "echo\r");
		CHECK(strstr(outbuf, "echo\r\nECHO ON\r\ncmd:") != NULL, "ECHO: on ('%s')", outbuf);
		type(&te, "echo off\r");
		outn = 0;
		type(&te, "dix\bsp\r");
		CHECK(strncmp(outbuf, "\r\nMYCALL G0ABC-7\r\n", 18) == 0, "ECHO OFF: the line's end, then DISPLAY ('%s')",
		      outbuf);
		CHECK(strchr(outbuf, '\b') == NULL && strstr(outbuf, "dix") == NULL, "ECHO OFF: nothing typed back");
		outn = 0;
		type(&te, "echo maybe\r");
		CHECK(strstr(outbuf, "?ECHO ON|OFF\r\nECHO OFF\r\n") != NULL, "ECHO: a bad value ('%s')", outbuf);
		type(&te, "echo on\r");
		outn = 0;
		type(&te, "x");
		CHECK(strcmp(outbuf, "x") == 0, "ECHO ON: echo again ('%s')", outbuf);
	}
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
