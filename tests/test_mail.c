// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The BPQ-style mail client (src/pkt/pkt_mail.c) against a fake link, fed what LinBPQ's BBS really says (6.0.26.1,
// recorded over its telnet port; over AX.25 the lines end in CR alone)
#include <stdio.h>
#include <string.h>

#include "pkt_mail.h"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char target[64], sent[2048];
static bool up, disc;

static bool con(const char *t, void *c) { (void)c; snprintf(target, sizeof target, "%s", t); return true; }
static void dis(void *c) { (void)c; disc = true; up = false; }
static bool snd(const char *l, void *c)
{
	(void)c;
	strncat(sent, l, sizeof sent - strlen(sent) - 2);
	strcat(sent, "|");
	return true;
}
static const pkt_mail_ops_t ops = { con, dis, snd };

static uint32_t now = 1000;
static void feed(pkt_mail_t *m, const char *s)
{
	pkt_mail_rx(m, (const uint8_t *)s, strlen(s), now);
	pkt_mail_poll(m, up, now);
}
static void tick(pkt_mail_t *m, uint32_t ms)
{
	now += ms;
	pkt_mail_poll(m, up, now);
}

int main(void)
{
	static pkt_mail_t m;
	pkt_mail_entry_t e;

	// The list line's forms (BPQ's ListMessage)
	CHECK(pkt_mail_parse_entry("1      07-Dec PN       6 2E0SIP         2E0SIP Second message", &e) && e.num == 1 &&
	      strcmp(e.date, "07-Dec") == 0 && strcmp(e.type, "PN") == 0 && e.size == 6 && strcmp(e.to, "2E0SIP") == 0 &&
	      strcmp(e.from, "2E0SIP") == 0 && strcmp(e.subject, "Second message") == 0, "a personal message, no @BBS");
	CHECK(pkt_mail_parse_entry("1204   06-Dec BN     1820 ALL    @WW     G0ABC  Net news this week", &e) &&
	      e.num == 1204 && strcmp(e.to, "ALL") == 0 && strcmp(e.from, "G0ABC") == 0 &&
	      strcmp(e.subject, "Net news this week") == 0, "a bulletin @WW (to '%s' from '%s' '%s')", e.to, e.from, e.subject);
	CHECK(pkt_mail_parse_entry("5      07-Dec PY       6 G0ABC-12@GB7PKT 2E0SIP Hi", &e) && strcmp(e.to, "G0ABC-12") == 0 &&
	      strcmp(e.from, "2E0SIP") == 0 && strcmp(e.subject, "Hi") == 0, "a 7-letter call with its @BBS run on");
	CHECK(!pkt_mail_parse_entry("de 2E0SIP>", &e) && !pkt_mail_parse_entry("Message #1 Killed", &e) &&
	      !pkt_mail_parse_entry("", &e), "not list lines");

	// A first login straight to the BBS: the SID, a new user's name, the prompt, then the list (LM) by itself
	pkt_mail_init(&m, &ops, NULL);
	CHECK(pkt_mail_open(&m, "2E0SIP-1", "", "2E0SIP", now) && strcmp(target, "2E0SIP-1") == 0, "open connects");
	CHECK(m.state == PKT_MAIL_CONNECTING && !pkt_mail_list(&m, now), "connecting: no operations yet");
	up = true;
	tick(&m, 2000);
	CHECK(m.state == PKT_MAIL_LOGIN, "connected: logging in");
	feed(&m, "\r*** CONNECTED to 2E0SIP-1\r[BPQ-6.0.26.1-IHJM$]\rPlease enter your Name\r>\r");
	CHECK(strcmp(sent, "2E0SIP|") == 0, "the name asked for, our call given (%s)", sent);
	sent[0] = 0;
	feed(&m, "Hello 2E0SIP. Latest Message is 0, Last listed is 0\rPlease enter your Home BBS using the Home "
		 "command.\r\rde 2E0SIP>\r");
	CHECK(m.state == PKT_MAIL_BUSY && strcmp(sent, "LM|") == 0, "at the prompt: LM (%s)", sent);
	feed(&m, "1      07-Dec PN       6 2E0SIP         2E0SIP Second message\r"
		 "3      07-Dec PN      40 2E0SIP@GB7PKT  G0ABC  Meeting on Tuesday\r\rde 2E0SIP>\r");
	CHECK(m.state == PKT_MAIL_READY && m.listed && m.nlist == 2 && m.list[1].num == 3 &&
	      strcmp(m.list[1].from, "G0ABC") == 0 && strcmp(m.status, "2 messages") == 0, "listed (%u, %s)", m.nlist,
	      m.status);

	// Read
	sent[0] = 0;
	CHECK(pkt_mail_read(&m, 1, now) && strcmp(sent, "R 1|") == 0, "R 1");
	feed(&m, "From: 2E0SIP\rTo: 2E0SIP\rType/Status: PN\rDate/Time: 07-Dec 03:39Z\rBid: 1_2E0SIP\r"
		 "Title: Second message\r\rBody\r\r\r[End of Message #1 from 2E0SIP]\rde 2E0SIP>\r");
	CHECK(m.read_done && m.msg_num == 1 && strstr(m.msg, "Title: Second message\n\nBody") != NULL &&
	      strstr(m.msg, "End of Message") == NULL && m.msg_len >= 2 && m.msg[m.msg_len - 1] == '\n' &&
	      m.msg[m.msg_len - 2] == 'y',
	      "the message, no end line, no blank lines after it ('%s')", m.msg);

	// Kill
	sent[0] = 0;
	CHECK(pkt_mail_kill(&m, 1, now) && strcmp(sent, "K 1|") == 0, "K 1");
	feed(&m, "Message #1 Killed\r\rde 2E0SIP>\r");
	CHECK(m.nlist == 1 && m.list[0].num == 3 && strcmp(m.status, "Message #1 Killed") == 0, "killed: out of the list");

	// Send: the title and the text when asked, /EX, the BBS's number for it
	sent[0] = 0;
	CHECK(!pkt_mail_send(&m, "G0ABC V X", "s", "b", now), "a call with spaces is refused");
	CHECK(pkt_mail_send(&m, "G0ABC", "Hello", "Line one\nLine two", now) && strcmp(sent, "SP G0ABC|") == 0, "SP");
	feed(&m, "Enter Title (only):\r");
	CHECK(strcmp(sent, "SP G0ABC|Hello|") == 0, "the title (%s)", sent);
	feed(&m, "Enter Message Text (end with /ex or ctrl/z)\r");
	CHECK(strcmp(sent, "SP G0ABC|Hello|Line one|Line two|/EX|") == 0, "the text, /EX (%s)", sent);
	feed(&m, "Message: 4 Bid:  4_2E0SIP Size: 18\r\rde 2E0SIP>\r");
	CHECK(m.state == PKT_MAIL_READY && strcmp(m.status, "Sent: message 4") == 0, "sent (%s)", m.status);
	// The BBS says no before the title
	CHECK(pkt_mail_send(&m, "NOCALL", "x", "y", now), "SP NOCALL");
	feed(&m, "Invalid Call\r\rde 2E0SIP>\r");
	CHECK(m.state == PKT_MAIL_READY && strcmp(m.status, "Invalid Call") == 0, "refused: the BBS's words (%s)",
	      m.status);

	// A long list's paging prompt answered
	sent[0] = 0;
	CHECK(pkt_mail_list(&m, now), "LM again");
	feed(&m, "<A>bort, <R Msg(s)>, <CR> = Continue..>\r");
	CHECK(strcmp(sent, "LM||") == 0, "paging: CR (%s)", sent);
	feed(&m, "de 2E0SIP>\r");

	// Leave
	sent[0] = 0;
	pkt_mail_close(&m, now);
	CHECK(m.state == PKT_MAIL_CLOSING && strcmp(sent, "B|") == 0, "B");
	feed(&m, "\r*** DISCONNECTED from 2E0SIP-1\r");
	CHECK(m.state == PKT_MAIL_IDLE, "closed");
	up = false;

	// Through a node: its CTEXT, quiet, "BBS"; its prompt prefix on the reply
	sent[0] = 0;
	CHECK(pkt_mail_open(&m, "2E0SIP-10", "", "2E0SIP", now), "open via the node");
	up = true;
	tick(&m, 1000);
	feed(&m, "\r*** CONNECTED to 2E0SIP-10\rWelcome to the 2E0SIP-10 test node\r");
	tick(&m, 2000);
	CHECK(sent[0] == 0, "not yet: it may still be talking");
	tick(&m, 3000);
	CHECK(strcmp(sent, "BBS|") == 0, "quiet: BBS (%s)", sent);
	feed(&m, "TEST:2E0SIP-10} Connected to BBS\r[BPQ-6.0.26.1-IHJM$]\rHello 2E0SIP. Latest Message is 4\r"
		 "de 2E0SIP>\r");
	CHECK(m.state == PKT_MAIL_BUSY && strcmp(sent, "BBS|LM|") == 0, "the BBS prompt: LM (%s)", sent);
	// The link drops mid-list
	up = false;
	tick(&m, 100);
	CHECK(m.state == PKT_MAIL_FAILED && strcmp(m.status, "The link went down") == 0, "link lost (%s)", m.status);

	// A node's prompt seen: BBS at once
	sent[0] = 0;
	CHECK(pkt_mail_open(&m, "2E0SIP-10", "", "2E0SIP", now), "open again");
	up = true;
	tick(&m, 500);
	feed(&m, "TEST:2E0SIP-10}\r");
	CHECK(strcmp(sent, "BBS|") == 0, "a node's prompt: BBS");
	// No BBS prompt ever
	tick(&m, 50000);
	CHECK(m.state == PKT_MAIL_FAILED && strcmp(m.status, "No BBS prompt") == 0 && disc, "no prompt: given up (%s)",
	      m.status);

	// No answer to the connect (the link layer's failure line)
	up = false;
	CHECK(pkt_mail_open(&m, "2E0SIP-1", "", "2E0SIP", now), "open, nobody there");
	feed(&m, "\r*** FAILURE with 2E0SIP-1\r");
	CHECK(m.state == PKT_MAIL_FAILED && strcmp(m.status, "No answer") == 0, "failure (%s)", m.status);

	// The BBS's greeting before the poll that sees the link up (the same tick)
	sent[0] = 0;
	up = false;
	CHECK(pkt_mail_open(&m, "2E0SIP-1", "", "2E0SIP", now), "open");
	pkt_mail_rx(&m, (const uint8_t *)"\r*** CONNECTED to 2E0SIP-1\r[BPQ-6.0.26.1-IHJM$]\rHello\rde 2E0SIP>\r", 65,
		    now);
	CHECK(m.state == PKT_MAIL_BUSY && strcmp(sent, "LM|") == 0, "the prompt taken: LM (%s, state %u)", sent, m.state);
	up = true;
	feed(&m, "de 2E0SIP>\r");
	pkt_mail_close(&m, now);
	feed(&m, "\r*** DISCONNECTED from 2E0SIP-1\r");
	up = false;

	// Through another node to a BBS that isn't its own: the node's CTEXT, quiet, "C bbs", "Connected to", the BBS
	sent[0] = 0;
	CHECK(pkt_mail_open(&m, "2E0SIP-1", "GB7NTH", "2E0SIP", now) && strcmp(target, "GB7NTH") == 0, "via: the node first");
	up = true;
	tick(&m, 500);
	CHECK(m.state == PKT_MAIL_NODE && strcmp(m.status, "Connected to GB7NTH") == 0, "at the node (%s)", m.status);
	feed(&m, "\r*** CONNECTED to GB7NTH\rWelcome to GB7NTH. Connected to the north since 1998\r");
	tick(&m, 2000);
	CHECK(sent[0] == 0, "via: not yet, it may still be talking");
	tick(&m, 3000);
	CHECK(strcmp(sent, "C 2E0SIP-1|") == 0, "via: C bbs, not BBS (%s)", sent);
	CHECK(strcmp(m.status, "Connecting to 2E0SIP-1") == 0, "via: on to the BBS (%s)", m.status);
	tick(&m, 60000);
	CHECK(m.state == PKT_MAIL_NODE, "via: a slow route is waited for");
	feed(&m, "NORTH:GB7NTH} Connected to SIPBBS:2E0SIP-1\r");
	CHECK(m.state == PKT_MAIL_LOGIN, "via: connected, logging in");
	tick(&m, 10000);
	CHECK(strcmp(sent, "C 2E0SIP-1|") == 0, "via: a slow greeting, no BBS sent into it (%s)", sent);
	feed(&m, "[BPQ-6.0.26.1-IHJM$]\r");
	tick(&m, 20000);
	CHECK(strcmp(sent, "C 2E0SIP-1|") == 0, "via: a BBS's greeting seen, no BBS sent (%s)", sent);
	feed(&m, "Hello 2E0SIP. Latest Message is 4\rde 2E0SIP>\r");
	CHECK(m.state == PKT_MAIL_BUSY && strcmp(sent, "C 2E0SIP-1|LM|") == 0, "via: the prompt, LM (%s)", sent);
	feed(&m, "de 2E0SIP>\r");
	pkt_mail_close(&m, now);
	feed(&m, "\r*** DISCONNECTED from GB7NTH\r");
	CHECK(m.state == PKT_MAIL_IDLE, "via: closed");
	up = false;

	// The node's prompt: "C bbs" at once; the home node asked for: "BBS" at it after its quiet
	sent[0] = 0;
	CHECK(pkt_mail_open(&m, "2E0SIP-7", "GB7NTH V G4XYZ", "2E0SIP", now) && strcmp(target, "GB7NTH V G4XYZ") == 0,
	      "via: a path to the node");
	CHECK(strcmp(m.status, "Connecting to GB7NTH") == 0, "via: the node's call alone (%s)", m.status);
	up = true;
	feed(&m, "\r*** CONNECTED to GB7NTH\rNORTH:GB7NTH}\r");
	CHECK(strcmp(sent, "C 2E0SIP-7|") == 0, "via: its prompt, C at once (%s)", sent);
	feed(&m, "NORTH:GB7NTH} Connected to SIPBPQ:2E0SIP-7\rWelcome to 2E0SIP\r");
	tick(&m, 16000);
	CHECK(strcmp(sent, "C 2E0SIP-7|BBS|") == 0, "via: the home node, quiet, BBS (%s)", sent);
	up = false;
	tick(&m, 100);

	// What a node says when it can't: its words, the link closed
	static const struct { const char *says, *status; } no[] = {
		{ "NORTH:GB7NTH} Failure with 2E0SIP-1\r", "Failure with 2E0SIP-1" },
		{ "NORTH:GB7NTH} Busy from 2E0SIP-1\r", "Busy from 2E0SIP-1" },
		{ "*** Failure with 2E0SIP-1\r", "Failure with 2E0SIP-1" },
		{ "NORTH:GB7NTH} Downlink connect needs port number - C P CALLSIGN\r", "The node has no route to the BBS" },
		{ "\r*** DISCONNECTED from GB7NTH\r", "The node disconnected" },
	};
	for (size_t i = 0; i < sizeof no / sizeof no[0]; i++) {
		sent[0] = 0;
		disc = false;
		CHECK(pkt_mail_open(&m, "2E0SIP-1", "GB7NTH", "2E0SIP", now), "via: open");
		up = true;
		feed(&m, "\r*** CONNECTED to GB7NTH\rNORTH:GB7NTH}\r");
		feed(&m, no[i].says);
		CHECK(m.state == PKT_MAIL_FAILED && strcmp(m.status, no[i].status) == 0 && (disc || i == 4),
		      "via: %s (%s)", no[i].status, m.status);
		up = false;
	}
	// No answer at all; left while still at the node: the link closed, nothing for a BBS sent
	disc = false;
	CHECK(pkt_mail_open(&m, "2E0SIP-1", "GB7NTH", "2E0SIP", now), "via: open");
	up = true;
	feed(&m, "\r*** CONNECTED to GB7NTH\rNORTH:GB7NTH}\r");
	tick(&m, 91000);
	CHECK(m.state == PKT_MAIL_FAILED && disc, "via: no answer, closed (%s)", m.status);
	disc = false;
	sent[0] = 0;
	CHECK(pkt_mail_open(&m, "2E0SIP-1", "GB7NTH", "2E0SIP", now), "via: open");
	up = true;
	feed(&m, "\r*** CONNECTED to GB7NTH\r");
	pkt_mail_close(&m, now);
	CHECK(disc && sent[0] == 0, "via: left at the node (%s)", sent);
	tick(&m, 100);
	CHECK(m.state == PKT_MAIL_IDLE, "via: closed");
	// The BBS itself picked as the node: straight to it
	CHECK(pkt_mail_open(&m, "2E0SIP-1", "2E0SIP-1", "2E0SIP", now) && !m.via, "via the BBS: direct");
	pkt_mail_close(&m, now);
	tick(&m, 100);

	// A reply that never ends
	sent[0] = 0;
	disc = false;
	CHECK(pkt_mail_open(&m, "2E0SIP-1", "", "2E0SIP", now), "open");
	up = true;
	tick(&m, 100);
	feed(&m, "de 2E0SIP>\r");
	feed(&m, "1      07-Dec PN       6 2E0SIP         2E0SIP Second message\r");
	tick(&m, 95000);
	CHECK(m.state == PKT_MAIL_FAILED && disc && strstr(sent, "LM|B|") != NULL, "no prompt after LM: B, closed (%s)",
	      sent);

	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
