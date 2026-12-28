// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors (MIT)
// Copyright (c) 2026 Sentinel6 Systems (changes, GPL-3.0-or-later)
// The DMR voice call stack (see dmr_call.h). Two independent halves share this file: the RX side (rx_*: is a call
// on our slot, and do we play it) and the TX side (tx_*: from PTT to the modem's tx_done). RX bursts are ignored while
// the modem transmits (their status can't be trusted then, docs/spec/dmr-modem.md 6.5).
#include <string.h>
#include "hal_time.h"
#include "dmr/call/dmr_call.h"
#include "dmr/call/s6_rxfilter.h"
#include "spdr/spdr_32.h"
#include "config.h"
#include "dmr/fec/dmrCach.h"
#include "dmr/fec/dmrFec.h"
#include "fec/rx_seen.h"
#if CONFIG_SFR
#include "dmr/sfr.h"
#endif
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
#include "dmr/dmrAes.h"
#endif
#if CONFIG_SFR && CONFIG_SFR_DUALPATH_RX
#include "dmr/ambe/ambeFec.h"
#define SFR_DUALPATH_DEPTH	3	// bursts held: the repeat of the first comes 90 ms later, after the talker's next
#endif

// RX trace into the debug link's log (see dmr_call.h). Host tests that don't link dlog build with DMR_RX_TRACE=0
#ifndef DMR_RX_TRACE
#define DMR_RX_TRACE	CONFIG_DEBUGLINK
#endif
#if DMR_RX_TRACE
#include "debuglink/dlog.h"
#endif

const uint8_t dmr_ambe_silence[DMR_AMBE_FRAME_BYTES] = { 0xB9, 0xE8, 0x81, 0x52, 0x61, 0x73, 0x00, 0x2A, 0x6B };

#if (DMR_CALL_EVQ_DEPTH & (DMR_CALL_EVQ_DEPTH - 1)) != 0 || DMR_CALL_EVQ_DEPTH > 128
#error "DMR_CALL_EVQ_DEPTH must be a power of two up to 128"
#endif

enum { RXC_NONE, RXC_PLAY, RXC_OTHER };
enum { TX_NONE, TX_ACCESS, TX_WAKE, TX_WAKE_LISTEN, TX_PERMIT, TX_ON, TX_END, TX_DENIED, TX_DATA, TX_DATA_END };

#define VOICE_PERIOD_MS		60	// one burst per frame on our slot
#define DUPLICATE_MS		40	// no slot counter from the modem: the same burst index again within this is a repeat
#define SUPERFRAME_SLOTS	12	// with the slot counter: the same index again sooner than this is a repeat

// --- Event queue: the modem callback is the only producer, dmr_call_poll() the only consumer ---

typedef struct {
	uint8_t kind;
	int8_t ts;
	bool has_burst;
	uint32_t arg;
	dmr_burst_t burst;
#if CONFIG_S6_TONES
	uint32_t at;	// hal_millis() in the modem's interrupt: the talk permit counts from there, not from the next poll
#endif
} evq_item_t;

static evq_item_t evq[DMR_CALL_EVQ_DEPTH];
#if CONFIG_SPDR
#define STAGE_FRAMES	(2 * DMR_AMBE_FRAMES_PER_BURST)	// an over in both slots goes out in blocks of six
#define BOTH_AHEAD	(2u * DMR_CALL_TX_MAX_INFLIGHT)
static const uint8_t silence_32[DMR_AMBE_FRAME_BYTES] = SPDR32_SILENCE;
#else
#define STAGE_FRAMES	DMR_AMBE_FRAMES_PER_BURST
#endif
static uint8_t evq_head;	// written by the producer
static uint8_t evq_tail;	// written by the consumer
static uint32_t evq_drops;
static dmr_call_stats_t stats;
static uint32_t evq_drops_base, tx_underruns_base;	// at the last dmr_call_reset_stats
static uint32_t tick_count;	// slot ticks, counted by the producer
static uint8_t tick_alt;	// consecutive ticks with the slot number alternating 1 / 2
static int8_t tick_ts;
// The last ticks' slot and flags (DMR_TICK_*), by tick number (tick_count after it) mod TICK_RING: dmr_call_tick_at
#define TICK_RING	8u
static uint8_t tick_ring[TICK_RING];
static uint32_t slc_good, slc_bad, slc_last;	// CACH short LCs (DMR_EV_SHORT_LC): good and bad CRCs, the last good
static void (*wake_fn)(void);	// dmr_call_set_wake; outlives dmr_call_init
static void (*wake_listen_fn)(bool listen);	// dmr_call_set_wake_listen; the same

// hal_dmr_modem_t.cach_ticks, only where a board in this build has such a modem (hal_traits.h)
#define MODEM_CACH_TICKS	(RFOUNDRY_PACKET_MODEM && s.modem->cach_ticks)

// --- Stack state ---

static struct {
	const hal_dmr_modem_t *modem;
	const dmr_voice_sink_t *sink;
	const dmr_voice_source_t *source;
	dmr_call_config_t cfg;
	bool configured;
	bool running;
	uint32_t now;		// time of the current / last poll
	dmr_call_view_t view;
	bool dirty;

	bool ptt;
	bool ptt_seen;		// PTT state as last handled by the poll

	// RX
	uint8_t rx;
	uint8_t call_lc[DMR_LC_BYTES];
	int8_t call_ts;
	bool rx_cc_known;	// view.rx_cc came from a burst that carries a color code (not burst A)
	bool have_index;
	uint8_t next_index;
	uint32_t last_voice_ms;	// last voice burst of the call played (arrival)
	uint32_t last_voice_slot;	// ... its slot counter from the modem, 0 = none
	uint32_t phase_slot;	// slot counter of the call's last voice burst whose slot is confirmed, 0 = none
	uint32_t last_rx_ms;	// last burst of the call (played or not)
	uint32_t last_activity_ms;	// last non-idle burst on our slot with our CC
	bool activity_seen;
	uint32_t last_data_ms;	// last data or CSBK burst on our slot with our CC (an ACK, SMS, ARS, IP)
	bool data_seen;
	uint32_t last_any_ms;	// last burst of any kind / CC (polite to all)
	bool any_seen;
	uint32_t slots_ms;	// last burst whose sync gave its slot number (TS1 / TS2 / BS), our CC
	bool slots_seen;
	uint32_t slot_rx_ms;	// last burst of ours with a known slot, sync or inherited: SFR start timing
	bool slot_rx_seen;
#if CONFIG_SFR
	sfrDedup_t sfr_dd;	// SFR user, both copies heard: the voice burst last taken, of either copy
#endif
#if CONFIG_SFR && CONFIG_SFR_DUALPATH_RX
	uint8_t vq_n;		// bursts in vq
#endif
	uint32_t last_call_end_ms;
	bool call_end_seen;
	bool rx_cut;			// the last call end was a reception's, not our transmission's (one to resume)
	bool rx_sync_cut;		// ... and the modem losing the channel ended it before its voice: the call may come back
					// with headers
	bool rx_voice_heard;		// the call being heard has had voice (a cut after that is not at its start)
	uint8_t term_lc[DMR_LC_BYTES];	// the LC of the last call a terminator ended, and when
	uint32_t term_ms;
	bool term_seen;
	dmr_ta_t ta;
	// late entry
	bool le_active;
	bool le_pair;		// two consecutive voice bursts seen
	uint8_t le_last_index;
	int8_t le_ts;		// the slot of the bursts counted (digital monitor hears both)
	uint32_t le_last_ms;
	bool le_held;		// le_burst: the last burst, its LC taken before the pair was complete
	dmr_burst_t le_burst;
	uint32_t le_burst_slot;
	// PI header heard before the call was (late entry after a missed voice LC header)
	bool pi_pending;
	uint32_t pi_pending_ms;
	uint8_t pi_pending_alg, pi_pending_key;
	uint32_t pi_pending_mi;
#if CONFIG_DMR_AES
	// where the call's bursts sit in the PI header's keystream (dmr_crypt_fn)
	bool crypt_have;	// crypt_n is known
	uint32_t crypt_n;	// the last burst played, counted from burst A of superframe 0
	uint32_t crypt_pi_ms;	// the PI header heard
#if CONFIG_S6_CODEPLUG
	// S6: the MI the voice bursts carry (late entry, dmrAesLateEntryMi)
	uint8_t mi_nib[6][3];
	uint8_t mi_mask;	// the bursts gathered of one superframe, bit 0 = A
	uint32_t mi_a_ms, mi_a_slot;	// its burst A
	bool mi_pi;		// the call's MI is its PI header's (else it was taken from the voice bursts)
	bool mi_resync;		// ... and the superframe before carried another MI: mi_resync_next must follow it
	uint32_t mi_resync_next;
	bool mi_w_ok;		// mi_w is word mi_w_sf of the sequence from mi_w_mi (mi_word)
	uint32_t mi_w_mi, mi_w_sf, mi_w;
	bool pi_before_lc;	// the call's LC says clear and came after the PI header held: that one is the call before's
#endif
#endif

	// repeater outbound
	uint32_t rpt_last_ms;
	bool rpt_seen;
	dmr_config_t mc;	// what the modem was last configured with (mc_ok)
	bool mc_ok;
	uint32_t tick_seen;

	// TX
	uint8_t tx;
	uint8_t tx_lc[DMR_LC_BYTES];
	dmr_target_t tx_target_used;
	uint8_t headers_left;
	uint8_t voice_index;
	uint32_t queued;
	uint32_t started;
	uint8_t queue_cap;	// the modem's free queue space right after tx_begin
	bool stop_req;
	bool tot_hit;
	uint8_t tail_holds;		// superframe boundaries passed with the source's tail still to send (voice_source_t.busy)
	bool tail_read;		// the source had a tail after the release: read to the over's end (silence after a final tone)
	bool ceased;		// the reverse channel stopped this over (rc_heard)
	uint32_t rc_cease_ms;	// the last cease heard, | 1 (0: none)
	uint8_t stage[STAGE_FRAMES][DMR_AMBE_FRAME_BYTES];
	uint8_t stage_n;
	// At the release, the frames the encoder already had (said before it), for what remains of the superframe
	uint8_t tail[5 * DMR_AMBE_FRAMES_PER_BURST][DMR_AMBE_FRAME_BYTES];
	uint8_t tail_n, tail_at;
	uint32_t tx_since;	// PTT handling start (access wait)
	uint32_t deadline;
	uint32_t wake_sent_ms;
	uint8_t wake_tries;
	bool wake_listening;	// wake_listen_fn was last told true
	bool slot_waiting;	// an aligned key-up is held for the modem's slot_verified, since slot_wait_ms
	uint32_t slot_wait_ms;
	bool rewoken;		// this key-up woke the repeater again after a voice start the modem gave up (tx_rewake)
	bool tx_listening;	// this over hears the repeater between its bursts (the modem's tx_listen)
	uint32_t tx_heard_ms;	// listening: the repeater's last burst heard during the over, or the over's first burst
	bool drop_wait;		// the repeater dropped under our over: ended, the repeater woken once the modem is done
	bool rpt_bursts;	// this channel's modem reports the repeater's bursts (BS sync), not only its slot numbers
	bool rx_echo;		// the call heard (RXC_OTHER) is our own over echoed by the repeater (own_echo)
	bool rx_opens, rx_shut;	// the call's last burst: decrypted; or refused, its key another one (rx_mute)
	uint32_t key_wait_ms;	// since when the call waits for its key (rx_mute)
	uint32_t permit_ms;	// the talk permit hold's start (TX_PERMIT)
	bool permit_done;	// this PTT press had its hold
	uint32_t tx_start_ms;	// the time-out counts from here
	bool tot_goes_on;	// tx_start_ms stays: the call goes on after its repeater dropped (tx_rewake)
	uint32_t tx_end_ms;	// the last voice call of ours ended (DMR_CALL_OWN_ECHO_MS)
#if CONFIG_S6_CODEPLUG
	uint8_t s6_skip;	// S6: burst A still to pass before a call from our own ID plays (own_echo)
#endif
	uint8_t hold_ts;	// the slot held after played voice (cfg.listen.ts_hold_ms), 0 = none
	uint32_t hold_ms;	// ... and when that voice was
	bool tx_end_seen;
	uint32_t tx_progress_ms;	// the modem last took a burst (queued or started): none for long and it has stalled
	// talker alias (and GPS Info) in alternate superframes
	uint8_t tx_ta[DMR_TA_LC_MAX + 1][DMR_LC_BYTES];	// the alias LCs, then our GPS Info
	uint8_t tx_ta_n;	// LCs in the rotation (alias and GPS)
	uint8_t tx_gps_at;	// tx_ta index of the GPS Info, 0xFF none
	uint8_t tx_sf;		// superframes started in this transmission
#if CONFIG_DMR_AES
	bool tx_pi;		// a PI header still to send (tx_crypt_alg)
	bool tx_crypt;		// this over is encrypted with tx_mi
	uint32_t tx_mi;
	uint32_t tx_crypt_n;	// voice bursts queued in this over
#endif
#if CONFIG_SPDR
	bool tx_scheme;		// this over is the channel scheme's (cfg.scheme)
	bool tx_both;		// ... and fills both time slots (SPDR 3200)
	uint32_t slot_busy_ms[2];	// voice or its start last heard in time slot 1, 2 (0: slot not known counts for both)
	bool slot_busy_seen[2];
	// PTT is up for less than DMR_CALL_SCHEME_HOLD_MS: the over goes on, its source muted
	bool tx_hold;
	uint32_t tx_hold_ms;
	uint8_t tx_scheme_pi[10];
	bool scheme_ready;	// the over's start is made (scheme_prepare) and not yet on the air
	dmr_target_t scheme_target;	// for whom
	uint8_t scheme_lc[DMR_LC_BYTES], scheme_pi[10];
	bool scheme_rx_odd;	// the sink's next frame is an odd one of its superframe (a scheme's frames may come in pairs)
	bool scheme_made;	// an over's secrets are with the scheme (tx_start), to be erased at its end (tx_end)
	uint8_t scheme_lead;	// voice LC headers in front of an over's start (dmr_call_scheme_lead)
	bool tx_source_on;	// the over's voice source was begun
	uint8_t tx_start_at, tx_start_n;	// the over's start: the next burst of it, how many there are
	// The over's data packet (the scheme's tx_packet): in the over's start, and again after the terminator
	bool tx_pkt_have;
	uint8_t tx_pkt[DMR_CALL_SCHEME_PACKET_BURSTS * 12];
	spdr_card_t card;	// the SPDR caller's CALL card
#endif
	uint8_t tx_emb_cur;	// what the modem spreads now: 0 the voice LC, 1 + n rotation LC n
	bool tx_gps_set;	// dmr_call_set_tx_gps
	dmr_gps_t tx_gps;

	// reply window
	dmr_target_t reply;
	uint32_t reply_until;
	bool reply_set;

	// data (dmr_call_data_tx): the list being sent, and where received data bursts go
	dmr_data_source_t data;
	bool data_active;	// a list is being sent or its repeater woken (TX_WAKE / TX_WAKE_LISTEN / TX_DATA*)
	bool data_staged;	// data_stage taken from the list but not queued yet
	dmr_tx_burst_t data_stage;
	dmr_data_rx_fn data_rx;
	void *data_rx_ctx;
	dmr_rx_tap_fn rx_tap;
	void *rx_tap_ctx;
	rx_seen_t lc_seen;	// listen.accept_bad_crc: LCs that failed their check lately
	uint32_t lc_seen_ms;	// ... the last of them
	bool bad_head;		// the header taken last failed its check: the burst after it may be an old one
} s;
#if CONFIG_SFR && CONFIG_SFR_DUALPATH_RX
// SFR user, dual-path RX: voice bursts taken but not played yet, oldest first (play order; s.vq_n of them). A burst waits
// while one of its frames failed the FEC and the other copy may still fix it. CPU only, so in the board's CPU RAM
static struct {
	dmr_burst_t b;
	uint32_t ms, slot;	// arrival, the modem's slot counter
	uint8_t bad;		// bit f: frame f failed the FEC
	bool wait;		// the other copy hasn't come yet
} vq[SFR_DUALPATH_DEPTH] RFOUNDRY_CPU_RAM;
#endif

// --- RX trace: one entry per burst event, packed into lines for the debug link's log ---
//
//   crx @<slot> <entry> <entry> ...
//   entry = <burst><ts><what>[<frames concealed before it>][/<slots since the previous entry>]
//   burst: A-F voice; data by type (never A-F): P PI header, H voice LC header, T terminator, K CSBK, M MBC header,
//          N MBC continuation, U data header, R rate 1/2, S rate 3/4, W rate 1, I idle, X other; L voice lost (event)
//   what:  p played, d repeat dropped, e not played (privacy, no key), x other CC, s other slot, o call not played
//          (filters), n no call yet (late entry waiting), t ignored while transmitting, h call (re)started from it,
//          k ended the call, - nothing to do
// The driver side logs the same entries ("drx", platform/stm32f4/hrc/dmr_glue.c), so the two can be diffed.

#if DMR_RX_TRACE
#define TRACE_PER_LINE	10
#define TRACE_IDLE_MS	300	// flush a part line after this long without a burst

static struct {
	bool off;
	char line[72];
	uint8_t len, n;
	uint32_t last_slot, last_ms;
	char what;		// for the event being handled
	uint16_t lost;
} tr;

static void tr_put(char c)
{
	if (tr.len < sizeof(tr.line) - 1)
		tr.line[tr.len++] = c;
}

static void tr_put_u(uint32_t v)
{
	char t[10];
	int n = 0;

	do {
		t[n++] = (char)('0' + v % 10);
		v /= 10;
	} while (v && n < 10);
	while (n)
		tr_put(t[--n]);
}

static void tr_flush(void)
{
	if (tr.n) {
		tr.line[tr.len] = '\0';
		dlog("%s", tr.line);
	}
	tr.n = 0;
	tr.len = 0;
}

static void tr_begin(void)
{
	tr.what = '-';
	tr.lost = 0;
}

static void tr_add(char burst, int8_t ts, uint32_t slot, uint32_t now)
{
	if (tr.off)
		return;
	if (tr.n == 0) {
		tr.len = 0;
		tr_put('c');
		tr_put('r');
		tr_put('x');
		tr_put(' ');
		tr_put('@');
		tr_put_u(slot);
	}
	tr_put(' ');
	tr_put(burst);
	tr_put((char)('0' + (ts >= 0 && ts <= 2 ? ts : 9)));
	tr_put(tr.what);
	if (tr.lost)
		tr_put_u(tr.lost);
	if (tr.n) {
		tr_put('/');
		tr_put_u(slot - tr.last_slot);
	}
	tr.last_slot = slot;
	tr.last_ms = now;
	if (++tr.n >= TRACE_PER_LINE)
		tr_flush();
}

static char tr_burst(const dmr_burst_t *b)
{
	static const char data[11] = { 'P', 'H', 'T', 'K', 'M', 'N', 'U', 'R', 'S', 'I', 'W' };

	if (b->kind == DMR_BURST_VOICE)
		return (char)('A' + b->voice_index % 6);
	return b->kind < sizeof(data) ? data[b->kind] : 'X';
}

// TX trace: each data list (no PTT), so that an unattended transmission shows in the log among the RX lines. Logged
// even with the RX trace off: there are few of them
//   ctx <tag> n<bursts>          given to the stack (its repeater wake-up comes first when needed)
//   ctx <tag> end <err> <ms>     off the air (err: dmr_tx_error_t, 0 sent whole) after ms
static void tr_tx(const char *tag, bool end, uint32_t a, uint32_t b)
{
	tr_flush();
	if (end)
		dlog("ctx %s end %u %u", tag != NULL ? tag : "data", (unsigned)a, (unsigned)b);
	else
		dlog("ctx %s n%u", tag != NULL ? tag : "data", (unsigned)a);
}

#define TR_WHAT(c)	(tr.what = (c))
#define TR_LOST(n)	(tr.lost = (uint16_t)(tr.lost + (n)))
#define TR_TX(tag, end, a, b)	tr_tx(tag, end, a, b)
#else
#define TR_WHAT(c)	((void)(c))
#define TR_LOST(n)	((void)(n))
#define TR_TX(tag, end, a, b)	((void)(tag), (void)(end), (void)(a), (void)(b))
#endif

void dmr_call_set_rx_trace(bool on)
{
#if DMR_RX_TRACE
	tr.off = !on;
	if (!on)
		tr.n = 0;
#else
	(void)on;
#endif
}

static bool elapsed(uint32_t now, uint32_t since, bool valid, uint32_t ms)
{
	return !valid || (uint32_t)(now - since) >= ms;
}

static bool before(uint32_t now, uint32_t deadline)
{
	return (int32_t)(now - deadline) < 0;
}

static bool same_target(dmr_target_t a, dmr_target_t b)
{
	return a.id == b.id && a.private_call == b.private_call;
}

static uint16_t fade_ms(void)
{
	return s.cfg.fade_ms ? s.cfg.fade_ms : DMR_CALL_FADE_MS;
}

static uint8_t reply_window_s(bool private_call)
{
	return private_call && s.cfg.reply_window_private_s ? s.cfg.reply_window_private_s : s.cfg.reply_window_s;
}

static bool reply_running(uint32_t now)
{
#if CONFIG_S6_CODEPLUG
	// S6: PTT always goes to the channel's Contact, as on the UV390 (its trxTalkGroupOrPcId is the Contact, or what
	// the user chose; nothing heard changes it). No reply window: not after a group call, a private call or
	// an All Call, and not after the own over
	(void)now;
	return false;
#else
	return s.reply_set && reply_window_s(s.reply.private_call) && before(now, s.reply_until) &&
		!same_target(s.reply, s.cfg.talk_target);
#endif
}

static dmr_target_t effective_target(uint32_t now)
{
	return reply_running(now) ? s.reply : s.cfg.talk_target;
}

static void set_reply(dmr_target_t t, uint32_t now)
{
	uint8_t w = reply_window_s(t.private_call);

	if (!w)
		return;
	s.reply = t;
	s.reply_until = now + (uint32_t)w * 1000u;
	s.reply_set = true;
	s.dirty = true;
}

static bool sfr_user(void)
{
	return CONFIG_SFR && s.cfg.sfr_user && !s.cfg.rmo;
}

// SFR user hearing both copies (first arrival or dual-path RX), and dual-path RX
static bool sfr_both(void)
{
	return sfr_user() && s.cfg.sfr_rx != DMR_SFR_RX_REPEATER;
}

#if CONFIG_SFR && CONFIG_SFR_DUALPATH_RX
static bool sfr_dualpath_rx(void)
{
	return sfr_user() && s.cfg.sfr_rx == DMR_SFR_RX_DUALPATH;
}
#endif

// Burst A has no color code on air (voice sync where B-F have the EMB): whatever CC the modem gives it is not the
// burst's (0x52 at A's report has held a junk one on the bench). Nor is that of a B-F whose EMB failed its check
// (crc_ok): its CC is noise, while its voice frames carry their own FEC
static bool cc_known(const dmr_burst_t *b)
{
	return !(b->kind == DMR_BURST_VOICE && (b->voice_index % 6 == 0 || !b->crc_ok));
}

// The slot number is known through a repeater (CACH), from TDMA direct mode sync, or for that superframe's
// follow-on voice bursts whose slot timing came from its sync
static bool ts_known(const dmr_burst_t *b)
{
	return b->ts != 0 &&
	       (s.cfg.rmo || b->sync == DMR_SYNC_BS || b->sync == DMR_SYNC_TS1 || b->sync == DMR_SYNC_TS2 ||
		(b->kind == DMR_BURST_VOICE && b->sync == DMR_SYNC_NONE &&
		 !elapsed(s.now, s.slots_ms, s.slots_seen, 6 * VOICE_PERIOD_MS)));
}

// A burst of the talker's own copy, not the repeat. TS framing: the slot is in the sync, and the modem numbers the
// bursts without one (voice B-F) from it. BS framing: the talker's bursts carry MS sync. MS framing: the copies look
// alike, and the call stays on the slot of the copy heard first
static bool sfr_direct(const dmr_burst_t *b)
{
	switch (s.cfg.rx_sync) {
	case DMR_SYNC_TS1:
	case DMR_SYNC_TS2:
		return b->sync == s.cfg.tx_sync || (b->ts != 0 && b->ts == (int8_t)s.cfg.ts);
	case DMR_SYNC_BS:
		return b->sync == DMR_SYNC_MS;
	default:
		return false;
	}
}

// DMO start timing. An SFR user keys in step with the repeater's slots (the sync told their numbers) when they were
// heard lately, else on its own clock: an aligned start with no slot numbers to go by would wait for a slot that never
// comes and be refused. Everyone else: in step with a station heard within align_ms
static dmr_timing_t dmo_timing(uint32_t now, uint32_t align_ms)
{
	if (sfr_user())
		return elapsed(now, s.slot_rx_ms, s.slot_rx_seen, DMR_CALL_ALIGN_MS) ? DMR_TIMING_OWN : DMR_TIMING_ALIGNED;
	return elapsed(now, s.last_activity_ms, s.activity_seen, align_ms) ? DMR_TIMING_OWN : DMR_TIMING_ALIGNED;
}

static uint8_t tx_sync(void)
{
	return sfr_user() ? s.cfg.tx_sync : (uint8_t)DMR_SYNC_NONE;
}

static bool tx_listen_on = DMR_CALL_TX_LISTEN;

void dmr_call_set_tx_listen(bool on)
{
	tx_listen_on = on;
}

static bool transmitting(void)
{
	return s.tx == TX_WAKE || s.tx == TX_ON || s.tx == TX_END || s.tx == TX_DATA || s.tx == TX_DATA_END;
}

// Keyed, nothing on the air yet: the wake-up queued, or a voice start waiting for its slot
static bool tx_waiting(void)
{
	return s.tx == TX_WAKE || (s.tx == TX_ON && s.started == 0);
}

// --- Modem event callback (producer) ---

static void on_event(const dmr_event_t *ev, void *ctx)
{
	(void)ctx;
	if (ev->kind == DMR_EV_SLOT_TICK) {
		int8_t ts = ev->ts;

		if ((ts == 1 || ts == 2) && tick_ts != 0 && ts != tick_ts) {
			if (tick_alt < 255)
				tick_alt++;
		} else {
			tick_alt = 0;
		}
		tick_ts = ts;
		tick_ring[(tick_count + 1u) % TICK_RING] = (uint8_t)((uint8_t)(ts & 3) | (uint8_t)(ev->flags << 2));
		__atomic_store_n(&tick_count, tick_count + 1, __ATOMIC_RELEASE);
		return;
	}
	if (ev->kind == DMR_EV_SHORT_LC) {
		if (dmrShortLcCrc8(ev->arg) == ev->flags) {
			__atomic_store_n(&slc_last, ev->arg & 0x0FFFFFFFu, __ATOMIC_RELAXED);
			__atomic_store_n(&slc_good, slc_good + 1, __ATOMIC_RELEASE);
		} else {
			__atomic_store_n(&slc_bad, slc_bad + 1, __ATOMIC_RELAXED);
		}
		return;
	}

	uint8_t head = evq_head;
	uint8_t tail = __atomic_load_n(&evq_tail, __ATOMIC_ACQUIRE);

	if ((uint8_t)(head - tail) >= DMR_CALL_EVQ_DEPTH) {
		evq_drops++;
		return;
	}
	evq_item_t *it = &evq[head & (DMR_CALL_EVQ_DEPTH - 1)];

	it->kind = ev->kind;
#if CONFIG_S6_TONES
	it->at = hal_millis();
#endif
	it->ts = ev->ts;
	it->arg = ev->arg | (ev->kind == DMR_EV_RC ? (uint32_t)ev->flags << 16 : 0u);
	it->has_burst = ev->kind == DMR_EV_BURST_RX && ev->burst != NULL;
	if (it->has_burst)
		it->burst = *ev->burst;
	__atomic_store_n(&evq_head, (uint8_t)(head + 1), __ATOMIC_RELEASE);
	// The end of a transmission: the receiver goes back at the next poll, and a reply can start 30 ms after the last
	// burst. Queued first, so the poll the wake brings sees it
	if ((ev->kind == DMR_EV_TX_DONE || ev->kind == DMR_EV_TX_REJECTED) && wake_fn != NULL)
		wake_fn();
}

static void evq_reset(void)
{
	evq_head = evq_tail = 0;
	tick_alt = 0;
	tick_ts = 0;
}

// --- RX side ---

static void sink_lost(uint8_t frames)
{
	stats.rx_lost_frames += frames;
	TR_LOST(frames);
	if (s.sink && s.sink->lost)
		while (frames--)
			s.sink->lost(s.sink->ctx);
}

static void le_reset(void)
{
	s.le_active = false;
	s.le_pair = false;
	s.le_held = false;
}

#if !CONFIG_S6_CODEPLUG
static bool group_listened(uint32_t tg, uint32_t now)
{
	const dmr_listen_filter_t *f = &s.cfg.listen;

	if (f->hear_all || tg == DMR_ID_ALL_CALL)
		return true;
	if (!s.cfg.talk_target.private_call && tg == s.cfg.talk_target.id)
		return true;
	if (reply_running(now) && !s.reply.private_call && tg == s.reply.id)
		return true;
	for (uint16_t i = 0; f->groups && i < f->group_count; i++)
		if (f->groups[i] == tg)
			return true;
	return f->group_ok && f->group_ok(tg, f->group_ctx);
}
#endif

// Our own call echoed by the repeater, which trails our terminator by a few bursts, or replays an over it heard while
// down once a wake-up in the same key-up starts it. Later, with no key-up, our ID as the source is a parrot or test
// service playing the call back, or a clone of the ID, and plays like any other (#294). Only a repeater (or a single
// frequency repeater) echoes us: on plain simplex only the key-up counts, as a hotspot's parrot can answer within the
// window. The window closes once the echo's terminator ends it (rx_burst): a call from our ID after that is a new one
#if CONFIG_S6_CODEPLUG
// S6, the UV390's rule instead (its HR-C6000.c skipCount; s6_rxfilter.h s6_rxf_src_plays): a call from our own ID is
// silent while we send, and after a late entry (a reception that began without the call's headers, as the repeater's
// tail of our over does) until two burst A of it have passed; from the second one on it plays. A call with source 0
// waits the same way. A call that begins with its headers plays at once, right behind our over too (a parrot). No
// repeater is asked for and no time after our over
static bool own_echo(const dmr_lc_t *l, uint32_t now)
{
	(void)now;
	return (l->src == s.cfg.own_id && s.tx != TX_NONE) || !s6_rxf_src_plays(l->src, s.cfg.own_id, s.s6_skip);
}

// A voice burst of a reception: burst A counts down, and at the second one the call from our own ID is judged again
// like any other call (rx_recheck)
static void rx_recheck(uint32_t now);
static void s6_skip_burst(const dmr_burst_t *b, uint32_t now)
{
	if (s.s6_skip == 0 || b->voice_index % 6 != 0 || s.tx != TX_NONE)
		return;
	if (--s.s6_skip == 0 && s.rx == RXC_OTHER && s.rx_echo) {
		s.rx_echo = false;
		rx_recheck(now);
	}
}
#else
static bool own_echo(const dmr_lc_t *l, uint32_t now)
{
	return l->src == s.cfg.own_id &&
	       (s.tx != TX_NONE ||
		((s.cfg.rmo || sfr_user()) && !elapsed(now, s.tx_end_ms, s.tx_end_seen, DMR_CALL_OWN_ECHO_MS)));
}
#endif

#if CONFIG_S6_CODEPLUG || CONFIG_SPDR
// S6: the channel as the UV390's destination rules see it (s6_rxfilter.h)
static void s6_rxf_fill(s6_rxf_t *in, bool private_call, uint32_t dst)
{
	const dmr_listen_filter_t *f = &s.cfg.listen;

	in->private_call = private_call;
	in->dst = dst;
	in->own_id = s.cfg.own_id;
	in->contact_id = s.cfg.talk_target.id;
	in->contact_private = s.cfg.talk_target.private_call;
	in->private_calls = !f->no_private;
	in->monitor = f->hear_all;
	in->groups = f->groups;
	in->group_count = f->groups != NULL ? f->group_count : 0;
}
#endif

static bool rx_accept(const dmr_lc_t *l, uint32_t now)
{
	if (own_echo(l, now))
		return false;
#if CONFIG_S6_CODEPLUG
	// S6: the UV390 1.5.0's destination rule and nothing wider: no reply window, no group hook
	s6_rxf_t in;

	s6_rxf_fill(&in, l->flco != DMR_FLCO_GROUP_VOICE, l->dst);
	return s6_rxf_dmr(&in);
#else
	if (l->flco == DMR_FLCO_GROUP_VOICE)
		return group_listened(l->dst, now);
	return l->dst == s.cfg.own_id || l->dst == DMR_ID_ALL_CALL || s.cfg.listen.hear_all;
#endif
}

static void dual_flush(void);

#if CONFIG_SPDR
static void scheme_rx(dmr_scheme_ev_t ev, const uint8_t *bytes, uint8_t burst, uint32_t now);
#endif

static void rx_end(uint32_t now)
{
#if CONFIG_SPDR
	if (s.cfg.scheme != NULL) {
		scheme_rx(DMR_SCHEME_EV_STOP, NULL, 0, now);
		return;
	}
#endif
	if (s.rx == RXC_NONE)
		return;
	if (s.rx == RXC_PLAY) {
		dual_flush();
		if (s.sink && s.sink->end)
			s.sink->end(s.sink->ctx);
		s.view.last_heard = s.view.caller;
		s.view.last_heard_ms = now;
		dmr_target_t t = { .id = s.view.caller.group ? s.view.caller.dst : s.view.caller.src,
				   .private_call = !s.view.caller.group };
		if (s.view.caller.group || s.view.caller.to_us)
			set_reply(t, now);
	}
	s.last_call_end_ms = now;
	s.call_end_seen = true;
	s.rx_cut = true;
	s.view.rx_faded = true;		// (the end mark's caller says otherwise)
	s.rx_sync_cut = false;
	s.rx = RXC_NONE;
	s.have_index = false;
	le_reset();
	s.dirty = true;
}

// The call that faded or lost its sync a moment ago, back with its own LC: one call with a hole in it, not two (a
// terminator did end it). By late entry after either end; by its headers only after the modem lost the channel before
// any voice (a receiver restart at the call's start), as headers after a fade or a lost terminator are the same
// talker's next over. A burst with no slot number (ts 0) matches either slot, both ways: a receiver resynchronizing
// (reports out of step) numbers no slot. Only the books: it plays as any call does
static bool rx_resuming(const uint8_t lc[DMR_LC_BYTES], const dmr_burst_t *b, uint32_t now)
{
	return s.rx_cut && !elapsed(now, s.last_call_end_ms, s.call_end_seen, DMR_CALL_RESUME_MS) &&
	       (b->ts == s.call_ts || s.call_ts == 0 || b->ts == 0) &&
	       memcmp(lc, s.call_lc, DMR_LC_BYTES) == 0 &&
	       (!s.term_seen || elapsed(now, s.term_ms, true, DMR_CALL_RESUME_MS) ||
		memcmp(lc, s.term_lc, DMR_LC_BYTES) != 0);
}

// The call's physical slot (other_slot): from the call's voice bursts, through a repeater only from numbered ones. There
// a burst with no slot number yet (the TC not locked after a receiver restart) may be the other slot's, and one such
// burst, carrying this call's LC, set the phase there: the call's own bursts were dropped until it faded (bench, a slot
// change). The call's slot label only from a burst whose slot is known (a direct mode label can be a guess)
static void phase_note(const dmr_burst_t *b, uint32_t slot)
{
	if (s.rx == RXC_NONE || slot == 0 || (s.cfg.rmo && !ts_known(b)))
		return;
	s.phase_slot = slot;
	if (s.call_ts == 0 && ts_known(b))
		s.call_ts = b->ts;
}

#if CONFIG_SPDR
// S6: receiving on a channel with a scheme (cfg.scheme). The scheme decides; here are the books, the screen and the sound
static bool scheme_match(uint32_t dst, uint32_t src, bool private_call, void *ctx)
{
	dmr_lc_t l = { .flco = private_call ? DMR_FLCO_UNIT_VOICE : DMR_FLCO_GROUP_VOICE, .dst = dst, .src = src };
	s6_rxf_t in;

	(void)ctx;
#if CONFIG_S6_CODEPLUG
	if (l.src == s.cfg.own_id && s.tx != TX_NONE)	// SPDR has no late entry rule for our own ID on the UV390
		return false;
#else
	if (own_echo(&l, s.now))
		return false;
#endif
	// The UV390 1.5.0's rule (its crypto/spdr_rx.c, destinationOk): our own ID, the contact's number, a number of the
	// RX group list, whatever the call's type. Nothing wider: hear_all, the all call ID, the reply window and the
	// group hook would let a call under another key in, as noise
	s6_rxf_fill(&in, private_call, dst);
	return s6_rxf_spdr(&in);
}

static void scheme_begin(uint32_t dst, uint32_t src, bool private_call, uint8_t rate, bool late, void *ctx)
{
	dmr_caller_t *c = &s.view.caller;

	(void)ctx;
	memset(c, 0, sizeof(*c));
	c->voice_rate = rate;
	c->src = src;
	c->dst = dst;
	c->group = !private_call;
	c->to_us = private_call && dst == s.cfg.own_id;	// a private call to the contact (the UV390 plays it) is not to us
	c->late_entry = late;
	c->encrypted = true;
	c->crypt_ok = true;	// S6 key icon: it opened with the channel's key (the 24-bit check), or it would not play
	s.view.call_start_ms = s.now;
	s.rx = RXC_PLAY;
	stats.rx_calls++;
	stats.rx_calls_played++;
	stats.rx_encrypted_calls++;
	if (late)
		stats.rx_late_entries++;
	if (private_call)
		stats.rx_private_calls++;
	if (s.sink && s.sink->begin)
		s.sink->begin(c, s.sink->ctx);
	s.scheme_rx_odd = false;
	s.dirty = true;
}

static void scheme_voice(const uint8_t v[SPDR_VOICE_BYTES], uint8_t burst, void *ctx)
{
	(void)ctx;
	stats.rx_voice_bursts++;
	TR_WHAT('p');
	// The sink counts frames from the call's start: burst B, D or F begins with an odd frame of its superframe, and
	// after a long gap not every lost burst was handed on. One lost frame puts the count right
	if (s.scheme_rx_odd != ((burst & 1u) != 0)) {
		sink_lost(1);
		s.scheme_rx_odd = !s.scheme_rx_odd;
	}
	s.scheme_rx_odd = !s.scheme_rx_odd;	// three frames on
	if (s.sink && s.sink->frame)
		for (int f = 0; f < DMR_AMBE_FRAMES_PER_BURST; f++)
			s.sink->frame(&v[f * DMR_AMBE_FRAME_BYTES], s.sink->ctx);
}

// 3200: 120 ms, six coder frames. NULL: they could not be repaired
static void scheme_block(const uint8_t *frames, void *ctx)
{
	uint8_t f[DMR_AMBE_FRAME_BYTES] = { 0 };

	(void)ctx;
	if (frames == NULL) {
		sink_lost(2 * DMR_AMBE_FRAMES_PER_BURST);
		return;
	}
	stats.rx_voice_bursts += 2;
	TR_WHAT('p');
	for (int i = 0; i < 2 * DMR_AMBE_FRAMES_PER_BURST; i++) {
		memcpy(f, &frames[8 * i], 8);
		if (s.sink && s.sink->frame)
			s.sink->frame(f, s.sink->ctx);
	}
	dmrAesWipe(f, sizeof(f));
}

static void scheme_lost(void *ctx)
{
	(void)ctx;
	sink_lost(DMR_AMBE_FRAMES_PER_BURST);
	s.scheme_rx_odd = !s.scheme_rx_odd;
}

// The caller goes to Last Heard as a DMR call's does. It is not a reply target: an SPDR channel talks to its contact
static void scheme_end(void *ctx)
{
	(void)ctx;
	if (s.rx != RXC_PLAY)
		return;
	if (s.sink && s.sink->end)
		s.sink->end(s.sink->ctx);
	s.view.last_heard = s.view.caller;
	s.view.last_heard_ms = s.now;
	s.rx = RXC_OTHER;
	memset(&s.view.caller, 0, sizeof(s.view.caller));
	s.last_call_end_ms = s.now;
	s.call_end_seen = true;
	s.dirty = true;
}

// A position packet of the channel's key for one of our destinations: on the card of its call
static void scheme_position(uint64_t v0, uint32_t src, bool fix, int32_t lat_e7, int32_t lon_e7, void *ctx)
{
	(void)ctx;
	spdr_card_packet(&s.card, s.now, v0, src & DMR_ID_MAX, fix, lat_e7, lon_e7);
}

// A position packet's destination, the UV390 1.5.0's rule (its crypto/spdr_rx.c, destinationOk): our own ID, the
// channel's contact whether it is a group or a private contact, or a group of the RX list. No rule about the source:
// a packet that carries our own ID is taken like any other
static bool scheme_packet_dst(uint32_t dst, void *ctx)
{
	s6_rxf_t in;

	(void)ctx;
	s6_rxf_fill(&in, false, dst);
	return s6_rxf_spdr(&in);
}

static const spdr_rx_host_t scheme_host = { .match = scheme_match, .begin = scheme_begin, .voice = scheme_voice,
					    .block = scheme_block, .lost = scheme_lost, .end = scheme_end, .position = scheme_position,
					    .packet_dst = scheme_packet_dst };

// The card follows the receiver: the caller while a call plays, then 10 s more
static void scheme_card(uint32_t now)
{
	if (s.card.wait.have) {
		if (s.cfg.scheme != NULL && s.cfg.scheme->rx_refused != NULL && s.cfg.scheme->rx_refused(s.card.wait.v0, s.cfg.scheme_ctx))
			spdr_card_wait_drop(&s.card);	// a call at a wrong rate shows nothing
		else if (transmitting())
			spdr_card_wait_release(&s.card);	// its call is not heard any more
	}
	if (s.cfg.scheme != NULL && s.rx == RXC_PLAY && s.cfg.scheme->rx_v0 != NULL && s.view.caller.src != 0)
		spdr_card_playing(&s.card, s.view.caller.src, !s.view.caller.group, s.cfg.scheme->rx_v0(s.cfg.scheme_ctx));
	else
		spdr_card_not_playing(&s.card, now);
}

void dmr_call_card_forget(void)
{
	spdr_card_forget(&s.card);
}

void dmr_call_card_release(void)
{
	spdr_card_wait_release(&s.card);
}

static void scheme_rx(dmr_scheme_ev_t ev, const uint8_t *bytes, uint8_t burst, uint32_t now)
{
	dmr_scheme_state_t st = DMR_SCHEME_IDLE;
	uint8_t rx, was = s.rx;

	if (s.cfg.scheme->rx != NULL)
		st = s.cfg.scheme->rx(ev, bytes, burst, now, &scheme_host, s.cfg.scheme_ctx);
	if (st != DMR_SCHEME_PLAYING)
		scheme_end(NULL);	// normally done: only a key changed under the call gets here with it playing
	rx = st == DMR_SCHEME_PLAYING ? RXC_PLAY : st == DMR_SCHEME_HEARING ? RXC_OTHER : RXC_NONE;
	if (rx == RXC_OTHER && s.rx == RXC_NONE) {
		// Something is there and not (yet) for us: no IDs, whatever its LC says
		memset(&s.view.caller, 0, sizeof(s.view.caller));
		s.view.call_start_ms = now;
	}
	if (rx == RXC_OTHER && was != RXC_OTHER)
		s.key_wait_ms = now;
	if (rx != RXC_NONE)
		s.view.caller.encrypted = true;
	if (rx != s.rx)
		s.dirty = true;
	s.rx = rx;
	s.last_rx_ms = now;
	s.call_ts = 0;
	s.phase_slot = 0;
	scheme_card(now);
}
#endif

// FID 0x53 is SPDR's: Codec 2 under its own encryption, noise to the AMBE decoder
static bool spdr_lc(const uint8_t lc[DMR_LC_BYTES])
{
	return (CONFIG_S6_CODEPLUG || CONFIG_SPDR) && lc[1] == 0x53;
}

// A voice LC (header, or embedded) for our slot: a new call, or a new talker on the call being heard
static void rx_lc(const uint8_t lc[DMR_LC_BYTES], const dmr_burst_t *b, bool late, uint32_t now)
{
	dmr_lc_t l;

	if (!dmr_lc_is_voice(lc))
		return;
	if (s.rx != RXC_NONE && memcmp(lc, s.call_lc, DMR_LC_BYTES) == 0)
		return;
	dmr_lc_unpack(lc, &l);

	bool continuing = s.rx != RXC_NONE;
	bool new_talker = !continuing || l.src != s.view.caller.src;
	bool resumed = !continuing && (late || s.rx_sync_cut) && rx_resuming(lc, b, now);

	if (s.rx == RXC_PLAY) {
		dual_flush();
		if (s.sink && s.sink->end)
			s.sink->end(s.sink->ctx);
	}

	memcpy(s.call_lc, lc, DMR_LC_BYTES);
	s.call_ts = b->ts;
	s.last_rx_ms = now;
	if (!continuing) {
		s.rx_voice_heard = false;
		s.phase_slot = 0;
	}
	if (new_talker) {
		dmr_ta_reset(&s.ta);
		s.view.caller.gps_valid = false;
	}

	dmr_caller_t *c = &s.view.caller;
	c->src = l.src;
	c->dst = l.dst;
	c->group = l.flco == DMR_FLCO_GROUP_VOICE;
	c->to_us = !c->group && l.dst == s.cfg.own_id;
	c->fid = l.fid;
	c->svc = l.svc;
	bool was_encrypted = continuing && c->encrypted;

#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
	s.pi_before_lc = continuing && (l.svc & DMR_SVC_PRIVACY) == 0;
#endif
	c->encrypted = (l.svc & DMR_SVC_PRIVACY) != 0 || was_encrypted;
	c->emergency = (l.svc & DMR_SVC_EMERGENCY) != 0;
	c->late_entry = late;
	memcpy(c->alias, s.ta.text, sizeof(c->alias));
	c->alias_complete = s.ta.complete;
	if (!continuing) {
		// A resumed call keeps its PI header: the talker sends one per over, and the keystream runs on from it.
		// S6, as the UV390: it does not. What comes back after the fade may be the talker's next over under a new
		// MI (terminator and headers lost), which would play as noise under the old one; the UV390 ends its stream
		// after the same 390 ms without a burst and joins again from the late entry, silent until then
		if (!resumed || CONFIG_S6_CODEPLUG) {
			c->pi_header = false;
			c->pi_alg = c->pi_key = 0;
			c->pi_mi = 0;
			c->crypt_ok = false;
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
			s.mi_pi = s.mi_resync = false;
#endif
#if CONFIG_DMR_AES
			s.crypt_have = false;
#endif
			s.rx_opens = s.rx_shut = false;
			s.key_wait_ms = now;
		}
		// Only to a call whose LC says it is encrypted: a stray PI header must not send a clear call through the hook
		if (s.pi_pending && (l.svc & DMR_SVC_PRIVACY) != 0 && !elapsed(now, s.pi_pending_ms, true, fade_ms())) {
			c->pi_header = true;	// heard just before the call was acquired
			c->pi_alg = s.pi_pending_alg;
			c->pi_key = s.pi_pending_key;
			c->pi_mi = s.pi_pending_mi;
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
			s.mi_pi = true;
			s.mi_resync = false;
#endif
#if CONFIG_DMR_AES
			s.crypt_pi_ms = s.pi_pending_ms;
			s.crypt_have = false;
#endif
			c->encrypted = true;
		}
#if CONFIG_SFR
		sfrDedupReset(&s.sfr_dd);
#endif
		if (resumed) {
			stats.rx_calls_resumed++;
		} else {
			s.view.call_start_ms = now;
			stats.rx_calls++;
			if (late)
				stats.rx_late_entries++;
			if (!c->group)
				stats.rx_private_calls++;
			if (c->emergency)
				stats.rx_emergency_calls++;
			if (c->encrypted)
				stats.rx_encrypted_calls++;
		}
	} else if (c->encrypted && !was_encrypted) {
		stats.rx_encrypted_calls++;
	}
	s.pi_pending = false;
	// The call's color code and slot as far as this burst tells them; rx_burst fills in the rest from the next ones
	s.rx_cc_known = cc_known(b);
	s.view.rx_cc = s.rx_cc_known ? b->cc : s.cfg.cc;
	s.view.rx_ts = ts_known(b) ? (uint8_t)b->ts : 0;

	s.rx = rx_accept(&l, now) ? RXC_PLAY : RXC_OTHER;
	s.rx_echo = s.rx == RXC_OTHER && own_echo(&l, now);
	if (spdr_lc(lc)) {
		// An SPDR call on a DMR channel: silent, and the bytes where the IDs would be are not IDs (S6)
		s.rx = RXC_OTHER;
		s.rx_echo = false;
		c->src = c->dst = 0;
		c->to_us = false;
		c->encrypted = true;
	}
	if (s.rx == RXC_PLAY && !continuing && !resumed)
		stats.rx_calls_played++;
	if (s.rx == RXC_PLAY && s.sink && s.sink->begin)
		s.sink->begin(c, s.sink->ctx);
	le_reset();
	s.dirty = true;
}

// The listen rules changed with the RF unchanged (a scan stop on another channel of the same frequency, color code and
// slot, a new talk target): a call being heard as not ours may be ours now. A call already playing keeps playing
static void rx_recheck(uint32_t now)
{
	dmr_lc_t l;

	dmr_lc_unpack(s.call_lc, &l);
	if (spdr_lc(s.call_lc) || !rx_accept(&l, now))
		return;
	s.rx = RXC_PLAY;
	stats.rx_calls_played++;
	if (s.sink && s.sink->begin)
		s.sink->begin(&s.view.caller, s.sink->ctx);
	s.dirty = true;
}

#if CONFIG_DMR_AES
// The burst number (from burst A of superframe 0, the one after the PI header) of burst i about to play: the next one
// with that index, plus whole superframes when the slot counter (2 slots a burst) or the time (60 ms a burst) says some
// went by unheard. The first burst after the PI header is placed by the time since it, to the nearest burst with its
// index (a late entry starts a superframe or two in)
static void crypt_advance(uint8_t i, uint32_t now, uint32_t slot)
{
	int32_t est;
	uint32_t n;

	if (!s.crypt_have) {
		est = (int32_t)((now - s.crypt_pi_ms) / VOICE_PERIOD_MS) - 1;
		n = i;
		while ((int32_t)n + 3 <= est)
			n += 6;
	} else {
		uint8_t d = (uint8_t)((i + 6 - s.crypt_n % 6) % 6);

		if (d == 0)
			d = 6;	// the same index again and not a repeat: a whole superframe went by
		// Unsigned: a slot counter that restarted gives a huge difference. Past the resume window it is not a gap
		// in this call, so the time decides
		uint32_t gap = slot - s.last_voice_slot;

		est = slot != 0 && s.last_voice_slot != 0 && gap <= 2u * (DMR_CALL_RESUME_MS / VOICE_PERIOD_MS + 6u)
			? (int32_t)(gap / 2)
			: (int32_t)((now - s.last_voice_ms + VOICE_PERIOD_MS / 2) / VOICE_PERIOD_MS);
		n = s.crypt_n + d;
		while ((int32_t)(n - s.crypt_n) + 3 <= est)
			n += 6;
	}
	s.crypt_n = n;
	s.crypt_have = true;
}

static bool crypt_rx(uint8_t v[DMR_VOICE_BYTES], uint8_t i)
{
	const dmr_caller_t *c = &s.view.caller;
	struct dmr_crypt_pos pos = { .alg = c->pi_alg, .key_id = c->pi_key, .mi = c->pi_mi,
				     .superframe = s.crypt_n / 6, .voice_index = i };

	return s.cfg.crypt(v, &pos, false, s.cfg.crypt_ctx);
}
#endif

#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
// S6, late entry as on the UV390 (its dmr_aes_hook.c): every voice burst carries 3 nibbles, and the 18 of a superframe
// give the MI of the superframe after it. Gathered from every voice burst of the slot, before a call is known too, so
// that a call whose headers were missed opens with the first superframe heard whole. A burst taken twice (held for
// its pair, then played) changes nothing
static void mi_gather(const dmr_burst_t *b, uint32_t now, uint32_t slot)
{
	uint8_t i = b->voice_index % 6;

	if (i == 0) {
		s.mi_mask = 0;
		s.mi_a_ms = now;
		s.mi_a_slot = slot;
	} else {
		// Of burst A's superframe: by the slot counter (2 slots a burst), else by the time (60 ms a burst)
		int32_t late = (int32_t)(now - s.mi_a_ms) - 60 * (int32_t)i;
		bool same = slot != 0 && s.mi_a_slot != 0 ? slot - s.mi_a_slot == 2u * i : late > -150 && late < 150;

		if ((s.mi_mask & 1u) == 0 || !same) {
			s.mi_mask = 0;
			return;
		}
	}
	dmrAesLateEntryNibbles(b->payload, s.mi_nib[i]);
	s.mi_mask |= (uint8_t)(1u << i);
}

// Word sf of the MI sequence that starts with mi. Kept from call to call: a superframe on is one step
static uint32_t mi_word(uint32_t mi, uint32_t sf)
{
	if (!s.mi_w_ok || s.mi_w_mi != mi || sf < s.mi_w_sf) {
		s.mi_w_mi = s.mi_w = mi;
		s.mi_w_sf = 0;
		s.mi_w_ok = true;
	}
	for (; s.mi_w_sf < sf; s.mi_w_sf++)
		s.mi_w = dmrAesMiNext(s.mi_w);
	return s.mi_w;
}

// The call goes on with the MI le from the next burst A: the superframe just heard becomes superframe 0 of the
// sequence one word before it, so the count of bursts (crypt_advance) runs on, lost superframes and all
static void mi_take(uint32_t le, uint8_t alg, uint8_t key_id)
{
	dmr_caller_t *c = &s.view.caller;

	c->pi_header = true;
	c->pi_alg = alg;
	c->pi_key = key_id;
	c->pi_mi = dmrAesMiPrev(le);
	c->encrypted = true;
	s.crypt_n = 5;
	s.crypt_have = true;
	s.mi_resync = false;
	s.dirty = true;
}

// After burst F of a call that says it is encrypted. The rules are the UV390's:
// - no PI header heard: the first MI that passes its check opens the call, with the channel's own key (the late entry
//   names no key);
// - opened that way: an MI that differs from the one counted on is taken at once (a wrong start corrects itself);
// - opened by its PI header: the count holds against one differing MI (bits that pass the check by chance, about 1 %
//   of superframes). Two superframes in a row that differ and follow each other move the call: it was a superframe off
static void mi_late_entry(void)
{
	dmr_caller_t *c = &s.view.caller;
	bool whole = s.mi_mask == 0x3Fu;
	uint32_t le;

	s.mi_mask = 0;
	if (s.cfg.rx_late_alg == 0 || s.cfg.crypt == NULL || (c->svc & DMR_SVC_PRIVACY) == 0)
		return;
	if (!whole || !dmrAesLateEntryMi(s.mi_nib, &le) || le == 0) {
		s.mi_resync = false;
		return;
	}
	if (!c->pi_header) {
		mi_take(le, s.cfg.rx_late_alg, s.cfg.rx_late_key_id);
		s.mi_pi = false;
		return;
	}
	if (!s.crypt_have || s.crypt_n % 6 != 5 || le == mi_word(c->pi_mi, s.crypt_n / 6 + 1)) {
		s.mi_resync = false;
		return;
	}
	if (!s.mi_pi || (s.mi_resync && le == s.mi_resync_next)) {
		mi_take(le, c->pi_alg, c->pi_key);
		return;
	}
	s.mi_resync = true;
	s.mi_resync_next = dmrAesMiNext(le);
}
#endif

static void rx_play_burst(const dmr_burst_t *b, uint32_t now, uint32_t slot);

// S6, a channel with a key: the call's LC says clear and no PI header came with it. Asked for every burst, and no burst
// is played before its call's LC is known, so nothing said in the clear is heard, however the call was joined
static bool rx_clear_muted(void)
{
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
	return s.cfg.rx_crypt_required && (s.view.caller.svc & DMR_SVC_PRIVACY) == 0 &&
	       (!s.view.caller.pi_header || s.pi_before_lc);
#else
	return false;
#endif
}

// slot: the modem's slot counter for the burst (0 = none). Bursts may arrive in batches, so a repeat is told by the
// burst index and the slot counter, never by arrival time (that is only the fallback for a modem without a counter)
static void rx_play(const dmr_burst_t *b, uint32_t now, uint32_t slot)
{
	bool was_ok = s.view.caller.crypt_ok;

#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
	mi_gather(b, now, slot);
#endif
	rx_play_burst(b, now, slot);
	if (s.cfg.listen.ts_hold_ms != 0 && s.cfg.rmo && s.view.rx_ts != 0) {
		s.hold_ts = s.view.rx_ts;
		s.hold_ms = now;
	}
	if (s.view.caller.crypt_ok != was_ok)
		s.dirty = true;
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
	if (b->voice_index % 6 == 5 && s.mi_mask != 0)
		mi_late_entry();
#endif
}

static void rx_play_burst(const dmr_burst_t *b, uint32_t now, uint32_t slot)
{
	uint8_t i = b->voice_index % 6;

	if (s.have_index) {
		uint8_t missing = (uint8_t)((i + 6 - s.next_index) % 6);

		if (missing == 5) {
			// The index of the burst just played (or just concealed for a voice-lost report): the same burst
			// again unless a whole superframe went by
			bool repeat = slot != 0 && s.last_voice_slot != 0
				? (uint32_t)(slot - s.last_voice_slot) < SUPERFRAME_SLOTS
				: (uint32_t)(now - s.last_voice_ms) < DUPLICATE_MS;

			if (repeat) {
				stats.rx_dup_dropped++;
				TR_WHAT('d');
				return;
			}
		}
		sink_lost((uint8_t)(missing * DMR_AMBE_FRAMES_PER_BURST));
	}
#if CONFIG_DMR_AES
	if (s.view.caller.pi_header)
		crypt_advance(i, now, slot);
#endif
	s.next_index = (uint8_t)((i + 1) % 6);
	s.have_index = true;
	s.last_voice_ms = now;
	s.last_voice_slot = slot;

	// Not the EMB PI bit: that is the pre-emption and power control indicator (a reverse channel), not privacy
	bool enc = (s.view.caller.svc & DMR_SVC_PRIVACY) || s.view.caller.pi_header;

	if (enc && !s.view.caller.encrypted) {
		s.view.caller.encrypted = true;
		stats.rx_encrypted_calls++;
		s.dirty = true;
	}
	s.view.caller.crypt_ok = false;		// until this burst too comes through the hook
	uint8_t v[DMR_VOICE_BYTES];
	bool pi = s.view.caller.pi_header;

	memcpy(v, b->payload, DMR_VOICE_BYTES);
	// A PI header: an MI-based scheme (docs/spec/gotchas.md 6.4) the static key hook can't undo, the crypt hook may.
	// No key: never play the scrambled voice
	bool mute = rx_clear_muted();
#if CONFIG_DMR_AES
	bool drop = mute || (pi ? !s.cfg.crypt || !crypt_rx(v, i) : !s.cfg.privacy);
#else
	bool drop = pi || !s.cfg.privacy;
#endif
	s.rx_shut = enc && pi && drop;		// this burst's key is known, and it is not ours
	s.rx_opens = enc && !drop;
	if (mute || (enc && drop)) {
		stats.rx_enc_dropped++;
		TR_WHAT('e');
		sink_lost(DMR_AMBE_FRAMES_PER_BURST);
		return;
	}
	if (enc && !pi)
		s.cfg.privacy(v, i, false, s.cfg.privacy_ctx);
	s.view.caller.crypt_ok = enc && pi;
	stats.rx_voice_bursts++;
	TR_WHAT('p');
	if (s.sink && s.sink->frame)
		for (int f = 0; f < DMR_AMBE_FRAMES_PER_BURST; f++)
			s.sink->frame(&v[f * DMR_AMBE_FRAME_BYTES], s.sink->ctx);
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
	dmrAesWipe(v, sizeof(v));	// a decrypted burst
#endif
}

#if CONFIG_SFR && CONFIG_SFR_DUALPATH_RX
// Bit f set: frame f of a voice burst failed the FEC (its C0 word, the one the vocoder can't do without)
static uint8_t frames_bad(const uint8_t v[DMR_VOICE_BYTES])
{
	uint8_t bits[AMBE_PARAM_BITS];
	uint8_t bad = 0;

	for (int f = 0; f < DMR_AMBE_FRAMES_PER_BURST; f++) {
		ambe_fec_result_t r;

		ambeFecDecode(&v[f * DMR_AMBE_FRAME_BYTES], bits, &r);
		if (r.c0_failed)
			bad |= (uint8_t)(1u << f);
	}
	return bad;
}

static void dual_pop(void)
{
	rx_play(&vq[0].b, vq[0].ms, vq[0].slot);
	s.vq_n--;
	memmove(&vq[0], &vq[1], s.vq_n * sizeof(vq[0]));
}

// Play the held bursts that are ready, in order: the head's other copy came, or it waited long enough
static void dual_drain(uint32_t now)
{
	while (s.vq_n && (!vq[0].wait || elapsed(now, vq[0].ms, true, DMR_SFR_DUALPATH_MS)))
		dual_pop();
}

static void dual_flush(void)
{
	while (s.vq_n)
		dual_pop();
	s.vq_n = 0;
}

// A voice burst of the call to play. Encrypted voice can't be checked (the FEC is over the scrambled bits): played
static void dual_take(const dmr_burst_t *b, uint32_t now, uint32_t slot)
{
	bool enc = (s.view.caller.svc & DMR_SVC_PRIVACY) || s.view.caller.pi_header;
	uint8_t bad = enc ? 0 : frames_bad(b->payload);

	if (bad == 0 && s.vq_n == 0) {
		rx_play(b, now, slot);
		return;
	}
	if (s.vq_n == SFR_DUALPATH_DEPTH)
		dual_pop();
	vq[s.vq_n].b = *b;
	vq[s.vq_n].ms = now;
	vq[s.vq_n].slot = slot;
	vq[s.vq_n].bad = bad;
	vq[s.vq_n].wait = bad != 0;
	s.vq_n++;
	if (bad)
		stats.rx_sfr_held++;
	dual_drain(now);
}

// The other copy of a burst already taken: a frame that failed the FEC in the held one is taken from it if it decodes
static void dual_other(const dmr_burst_t *b, uint32_t now)
{
	for (uint8_t k = 0; k < s.vq_n; k++) {
		if (!vq[k].wait || vq[k].b.voice_index % 6 != b->voice_index % 6)
			continue;
		uint8_t other = frames_bad(b->payload);

		for (int f = 0; f < DMR_AMBE_FRAMES_PER_BURST; f++) {
			uint8_t m = (uint8_t)(1u << f);

			if ((vq[k].bad & m) && !(other & m)) {
				memcpy(&vq[k].b.payload[f * DMR_AMBE_FRAME_BYTES], &b->payload[f * DMR_AMBE_FRAME_BYTES],
				       DMR_AMBE_FRAME_BYTES);
				vq[k].bad &= (uint8_t)~m;
				stats.rx_sfr_fixed++;
			}
		}
		vq[k].wait = false;
		break;
	}
	dual_drain(now);
}
#else
static void dual_flush(void)
{
}
#endif

// A voice burst of a call being played: straight to the sink, or through the dual-path RX queue
static void rx_voice(const dmr_burst_t *b, uint32_t now, uint32_t slot)
{
#if CONFIG_SFR && CONFIG_SFR_DUALPATH_RX
	if (sfr_dualpath_rx()) {
		dual_take(b, now, slot);
		return;
	}
#endif
	rx_play(b, now, slot);
}

// Voice with no call: start one from the embedded LC once two consecutive bursts were seen (a lone burst is noise).
// An LC that comes with the first burst is held with it until the next one makes the pair, then both are played: the
// HR_C7000 reports voice only once it has the LC, so its first burst carries it (HIL 2026-10-15: dropping it made the
// call wait for the next LC at F, 13 bursts instead of 18).
// The stale LC (a modem's sticky LC buffer still holding the previous call's) is the driver's to filter: lc_valid on
// a voice burst is an LC of this reception (docs/spec/dmr-modem.md 2.4, 6.1). Checking again here against the
// previous call's LC cost a whole superframe more whenever the same talker called again (HIL 2026-10-10: a late entry
// played from the fourth superframe heard instead of the third)
static void rx_late_entry(const dmr_burst_t *b, uint32_t now, uint32_t slot)
{
	uint8_t i = b->voice_index % 6;

	TR_WHAT('n');
	bool held = false;

	if (!s.le_active || elapsed(now, s.le_last_ms, true, fade_ms())) {
		le_reset();
		s.le_active = true;
		s.le_ts = b->ts;
#if CONFIG_S6_CODEPLUG
		s.s6_skip = S6_RXF_SKIP_LATE;	// a reception that begins without headers (UV390: skipCount = 2)
#endif
	} else if (b->ts != s.le_ts && s.cfg.listen.both_ts && ts_known(b)) {
		return;	// both slots heard: the slot counted first, so a pair or a held burst never spans the two calls
	} else if (i == (s.le_last_index + 1) % 6) {
		s.le_pair = true;
		held = s.le_held;
	}
	s.le_held = false;
	s.le_last_index = i;
	s.le_last_ms = now;
#if CONFIG_S6_CODEPLUG
	s6_skip_burst(b, now);
#endif

	const dmr_burst_t *from = b;	// the burst whose LC starts the call

	if (!b->lc_valid || !dmr_lc_is_voice(b->lc)) {
		if (!held)
			return;
		from = &s.le_burst;
	}
	// The call a terminator just ended: its last voice bursts reported after the terminator (the modem's reports come
	// in batches) are not a new call. HIL 2026-10-10: one bench call counted as two or three, the extra ones without
	// voice of their own
	if (s.term_seen && !elapsed(now, s.term_ms, true, fade_ms()) && memcmp(from->lc, s.term_lc, DMR_LC_BYTES) == 0) {
		stats.rx_term_dropped++;
		return;
	}

	if (!s.le_pair) {
		s.le_burst = *b;
		s.le_burst_slot = slot;
		s.le_held = true;
		return;
	}
	rx_lc(from->lc, from, true, now);
	s.have_index = false;
	TR_WHAT('o');
	if (s.rx == RXC_PLAY) {
		if (held)
			rx_play(&s.le_burst, now, s.le_burst_slot);
		rx_play(b, now, slot);
	}
#if DMR_RX_TRACE
	if (tr.what == 'p')
		tr.what = 'h';
#endif
}

static void rx_embedded(const dmr_burst_t *b, uint32_t now)
{
	uint8_t flco = b->lc[0] & 0x3F;

	if (dmr_lc_is_voice(b->lc)) {
		if (memcmp(b->lc, s.call_lc, DMR_LC_BYTES) != 0) {
			rx_lc(b->lc, b, true, now);	// a new talker without a header (repeater)
			s.have_index = false;
		}
	} else if (flco >= DMR_FLCO_TA_HEADER && flco <= DMR_FLCO_TA_BLOCK3) {
#if CONFIG_DMR_TALKER_ALIAS
		bool was = s.ta.complete;

		if (dmr_ta_push(&s.ta, b->lc)) {
			memcpy(s.view.caller.alias, s.ta.text, sizeof(s.view.caller.alias));
			s.view.caller.alias_complete = s.ta.complete;
			if (s.ta.complete && !was)
				stats.rx_alias_complete++;
			s.dirty = true;
		}
#endif
	} else if (flco == DMR_FLCO_GPS) {
#if CONFIG_DMR_GPS
		dmr_gps_t g;

		if (dmr_gps_decode(b->lc, &g)) {
			stats.rx_gps++;
			if (!s.view.caller.gps_valid || memcmp(&g, &s.view.caller.gps, sizeof(g)) != 0) {
				s.view.caller.gps = g;
				s.view.caller.gps_valid = true;
				s.dirty = true;
			}
		}
#endif
	}
}

// A PI header (data type 0, TS 102 361-1 7.1.2): 80 bits of privacy information and a CRC-CCITT masked 0x6969. It
// marks the call as protected. Its octets are read in the DMRA layout (alg, 0x10, key ID, 32-bit MI, 3 more,
// docs/spec/dmr-voice.md 5.1) for the screens, the debug link and the MI-based schemes (dmr_crypt_fn); the static key
// schemes need none of it. It comes between the voice LC header and burst A, so the call it belongs to is usually
// running; if not (header missed), it is held for the late entry
static uint32_t pi_mi(const uint8_t *p)
{
	return ((uint32_t)p[3] << 24) | ((uint32_t)p[4] << 16) | ((uint32_t)p[5] << 8) | p[6];
}

static bool pi_header_ok(const dmr_burst_t *b)
{
	bool ok = b->crc_ok;

	if (b->len >= 12) {
		uint16_t crc = (uint16_t)(dmr_crc_ccitt(b->payload, 10) ^ DMR_CRC_MASK_PI);

		ok = b->payload[10] == (uint8_t)(crc >> 8) && b->payload[11] == (uint8_t)crc;
	}
	return ok && b->len >= 10;
}

static void rx_pi_header(const dmr_burst_t *b, uint32_t now)
{
	if (!pi_header_ok(b))
		return;
	stats.rx_pi_headers++;
	if (s.rx == RXC_NONE) {
		s.pi_pending = true;
		s.pi_pending_ms = now;
		s.pi_pending_alg = b->payload[0];
		s.pi_pending_key = b->payload[2];
		s.pi_pending_mi = pi_mi(b->payload);
		return;
	}

	dmr_caller_t *c = &s.view.caller;

	if (!c->encrypted)
		stats.rx_encrypted_calls++;
	c->pi_header = true;
	c->pi_alg = b->payload[0];
	c->pi_key = b->payload[2];
	c->pi_mi = pi_mi(b->payload);
	c->encrypted = true;
#if CONFIG_DMR_AES
	s.crypt_have = false;	// a new MI: superframe 0 starts at the next burst A
	s.crypt_pi_ms = now;
#if CONFIG_S6_CODEPLUG
	s.mi_pi = true;
	s.mi_resync = false;
	s.pi_before_lc = false;
#endif
#endif
	s.dirty = true;
}

static bool rx_header_lc(const dmr_burst_t *b, uint8_t mask, uint8_t lc[DMR_LC_BYTES], uint32_t now)
{
	// The LC from the burst's own info bits (the modem's LC buffer may still hold the previous call, gotcha 1.4)
	bool full = b->len >= DMR_LC_FULL_BYTES;
	if (full ? dmr_lc_decode_full(b->payload, mask, lc) >= 0 || dmr_lc_decode_full(b->payload, 0, lc) >= 0 :
		   b->lc_valid && b->crc_ok) {
		if (!full) {
			memcpy(lc, b->lc, DMR_LC_BYTES);
		}
		return true;
	}
	// The channel's Accept invalid CRC: an LC that fails its check is taken when the same LC failed lately (a system
	// that sends every LC that way repeats it; noise rarely does). The RS code is systematic: the LC is the first 9
	const uint8_t *raw = full ? b->payload : b->lc;
	if (!s.cfg.listen.accept_bad_crc) {
		return false;
	}
#if CONFIG_S6_CODEPLUG
	// Not an end mark: the modem holds the channel busy after a damaged one, and a PTT that waits for the free channel
	// was refused for good. The call ends by its fade time. And a header repeats within the call's start, or it is
	// another call's
	if (mask == DMR_RS_MASK_TERMINATOR) {
		return false;
	}
	if (now - s.lc_seen_ms > 1000u) {
		memset(&s.lc_seen, 0, sizeof(s.lc_seen));
	}
	s.lc_seen_ms = now;
#else
	(void)now;
#endif
	if (!rx_seen(&s.lc_seen, raw, DMR_LC_BYTES)) {
		return false;
	}
	memcpy(lc, raw, DMR_LC_BYTES);
	stats.rx_lc_taken++;
	return true;
}

// A burst of another color code than ours (the modem doesn't filter with any_cc, polite to all or two CCs). Burst A, or a
// B-F whose EMB failed its check, is never filtered on its color code (cc_known: every A was dropped here once, three
// frames concealed per superframe, and a dropped bad-EMB burst lost three good frames each time)
static bool cc_other(const dmr_burst_t *b)
{
	return !s.cfg.listen.any_cc && cc_known(b) && b->cc != s.cfg.cc &&
	       !(sfr_user() && s.cfg.cc2 >= 0 && b->cc == s.cfg.cc2);
}

#if CONFIG_SPDR
// What the scheme is told next: the burst's slot, and whether it is the channel's
static void scheme_where(const dmr_burst_t *b, bool own)
{
	if (s.cfg.scheme->rx_burst != NULL)
		s.cfg.scheme->rx_burst(ts_known(b) ? (uint8_t)b->ts : 0, own, NULL, s.cfg.scheme_ctx);
}

static void scheme_burst(const dmr_burst_t *b, bool own, uint32_t now)
{
	uint8_t lc[DMR_LC_BYTES];

	scheme_where(b, own);

	switch (b->kind) {
	case DMR_BURST_VOICE_LC_HEADER:
		if (rx_header_lc(b, DMR_RS_MASK_VOICE_HEADER, lc, now))
			scheme_rx(DMR_SCHEME_EV_LC, lc, 0, now);
		break;
	case DMR_BURST_TERMINATOR_LC:
		if (rx_header_lc(b, DMR_RS_MASK_TERMINATOR, lc, now))
			scheme_rx(DMR_SCHEME_EV_TERMINATOR, lc, 0, now);
		break;
	case DMR_BURST_PI_HEADER:
		if (pi_header_ok(b)) {
			stats.rx_pi_headers++;
			scheme_rx(DMR_SCHEME_EV_PI, b->payload, 0, now);
		}
		break;
	case DMR_BURST_VOICE:
		if (b->lc_valid)
			scheme_rx(DMR_SCHEME_EV_LC_EMBEDDED, b->lc, 0, now);
		scheme_rx(DMR_SCHEME_EV_VOICE, b->payload, b->voice_index % 6, now);
		break;
	case DMR_BURST_DATA_HEADER:	// the position packet's three bursts; the scheme checks every byte
	case DMR_BURST_RATE_12_DATA:
		if (b->len >= 12)
			scheme_rx(b->kind == DMR_BURST_DATA_HEADER ? DMR_SCHEME_EV_DATA_HEADER : DMR_SCHEME_EV_DATA_BLOCK, b->payload, 0, now);
		break;
	default:
		break;		// other data and signaling: not on this channel
	}
}
#endif

#if CONFIG_SPDR
// A burst on a channel with a scheme, before anything else: which slots are in use, and is it the channel's? Through a repeater a
// one-slot channel is one slot, but a call at 3200 is in both, so the scheme gets the other slot's bursts too. Nothing else does: they
// are no activity here, and a call there makes this channel not busy. True: it was the other slot's
static bool scheme_slot(const dmr_burst_t *b, uint32_t now)
{
	bool known = ts_known(b);
	bool echo = s.cfg.rmo && !elapsed(now, s.tx_end_ms, s.tx_end_seen, DMR_CALL_OWN_ECHO_MS);

	if (!echo && b->kind != DMR_BURST_IDLE && b->kind != DMR_BURST_TERMINATOR_LC && b->kind != DMR_BURST_CSBK) {
		for (int i = 0; i < 2; i++) {
			if (!known || b->ts == i + 1) {
				s.slot_busy_ms[i] = now;
				s.slot_busy_seen[i] = true;
			}
		}
	}
	if (!s.cfg.rmo || !known || b->ts == (int8_t)s.cfg.ts || s.cfg.listen.both_ts ||
	    (s.cfg.scheme->tx_both != NULL && s.cfg.scheme->tx_both(s.cfg.scheme_ctx)))
		return false;
	if (cc_other(b))
		return true;
	if (b->sync == DMR_SYNC_BS) {	// the repeater is up, whichever slot says so
		s.rpt_last_ms = now;
		s.rpt_seen = true;
		s.rpt_bursts = true;
		s.slots_ms = now;
		s.slots_seen = true;
	}
	scheme_burst(b, false, now);	// (also the location packet: a call at 3200 has it in slot 1)
	return true;
}
#endif

static void rx_burst(const dmr_burst_t *b, uint32_t now, uint32_t slot)
{
	if (transmitting()) {
		stats.rx_in_tx++;
		// Our repeater's: another color code's (a neighbor on the same frequency) would hide a drop under our over
		if (b->sync == DMR_SYNC_BS && !cc_other(b)) {
			stats.rx_bs_in_tx++;
			s.tx_heard_ms = now;
			s.rpt_last_ms = now;	// listening: the repeater heard between our bursts
			s.rpt_seen = s.rpt_bursts = true;
		}
		TR_WHAT('t');
		return;
	}
#if CONFIG_SPDR
	if (s.cfg.scheme != NULL && scheme_slot(b, now))
		return;		// the other slot's: seen to there
#endif
	s.last_any_ms = now;
	s.any_seen = true;

	if (cc_other(b)) {
		stats.rx_cc_dropped++;
		TR_WHAT('x');
		return;
	}
	if (b->sync == DMR_SYNC_BS) {
		s.rpt_last_ms = now;
		s.rpt_seen = true;
		s.rpt_bursts = true;
	}
	if (s.rx_tap && s.rx_tap(b, now, s.rx_tap_ctx))
		return;
	bool slot_known = ts_known(b);

	// Only a sync renews the slot numbers, so sync-less bursts inherit them for one superframe and no longer
	if (slot_known && b->sync != DMR_SYNC_MS && b->sync != DMR_SYNC_NONE) {
		s.slots_ms = now;
		s.slots_seen = true;
	}
	if (slot_known && b->sync != DMR_SYNC_MS) {
		s.slot_rx_ms = now;
		s.slot_rx_seen = true;
	}
	// An SFR user hearing only the repeat drops the talker's own copy; one hearing both takes either slot
	if (sfr_user() && !sfr_both() && sfr_direct(b)) {
		stats.rx_sfr_direct++;
		TR_WHAT('s');
		return;
	}
	// Once a call is active, slot-counter parity is its physical slot. Some modems relabel that slot mid-call (#509).
	bool have_call_phase = s.rx != RXC_NONE && slot != 0 && s.phase_slot != 0;
	bool other_slot = have_call_phase
		? ((slot - s.phase_slot) & 1u) != 0
		: (!sfr_user() && !s.cfg.listen.both_ts && slot_known && b->ts != s.cfg.ts) ||
			  (s.rx != RXC_NONE && b->ts != 0 && s.call_ts != 0 && b->ts != s.call_ts);

	// Both slots heard, and voice was played on one a moment ago: that slot only, until the hold is over
	if (s.hold_ts != 0) {
		if (!s.cfg.listen.both_ts || elapsed(now, s.hold_ms, true, s.cfg.listen.ts_hold_ms))
			s.hold_ts = 0;
		else if (s.rx == RXC_NONE && slot_known && b->ts != s.hold_ts)
			other_slot = true;
	}

#if CONFIG_SPDR
	if (s.cfg.scheme != NULL)
		other_slot = false;	// (scheme_slot)
#endif
	if (!sfr_both() && other_slot) {
		stats.rx_ts_dropped++;
		TR_WHAT('s');
		return;
	}
	if (b->kind != DMR_BURST_IDLE) {
		s.last_activity_ms = now;
		s.activity_seen = true;
	}
	if (b->rssi_dbm != 0 && b->rssi_dbm != s.view.rssi_dbm) {
		int d = b->rssi_dbm - s.view.rssi_dbm;

		if (d >= 2 || d <= -2)
			s.dirty = true;
		s.view.rssi_dbm = b->rssi_dbm;
	}

	uint8_t lc[DMR_LC_BYTES];
	uint32_t taken;
	bool old_voice;

#if CONFIG_SPDR
	if (s.cfg.scheme != NULL) {
		scheme_burst(b, true, now);
		return;
	}
#endif
	switch (b->kind) {
	case DMR_BURST_VOICE_LC_HEADER:
		taken = stats.rx_lc_taken;
		if (rx_header_lc(b, DMR_RS_MASK_VOICE_HEADER, lc, now)) {
			bool was = s.rx != RXC_NONE && memcmp(lc, s.call_lc, DMR_LC_BYTES) == 0;

			// The modem does not trust such a header, so it stores no voice until the first burst has told it
			s.bad_head = stats.rx_lc_taken != taken;

#if CONFIG_S6_CODEPLUG
			// A reception that begins with the call's headers (UV390: skipCount = 0). Not one that was under way
			// without them
			if (s.rx == RXC_NONE && (!s.le_active || elapsed(now, s.le_last_ms, true, fade_ms())))
				s.s6_skip = S6_RXF_SKIP_HEADER;
#endif
			rx_lc(lc, b, false, now);
			if (s.rx != RXC_NONE) {
				s.last_rx_ms = now;
				if (was && sfr_both())
					break;	// the other copy of the call's header: its voice may be playing already
				s.have_index = true;
				s.next_index = 0;
				s.last_voice_ms = now;
				s.last_voice_slot = slot;
				TR_WHAT(was ? '-' : (s.rx == RXC_PLAY ? 'h' : 'o'));
			}
		}
		break;
	case DMR_BURST_TERMINATOR_LC:
		if (s.rx != RXC_NONE && rx_header_lc(b, DMR_RS_MASK_TERMINATOR, lc, now)) {
			dmr_lc_t l;

			dmr_lc_unpack(lc, &l);
			// Our own terminator echoed by the repeater ends only a call from our ID with its LC: a parrot's (#294)
			if (l.src == s.cfg.own_id && memcmp(lc, s.call_lc, DMR_LC_BYTES) != 0)
				break;
			// Through a repeater only the call's own terminator ends it (the timeout does the rest)
			if (s.cfg.rmo && memcmp(lc, s.call_lc, DMR_LC_BYTES) != 0)
				break;
			// The echo of our over ended: what our ID sends next is a new call, a parrot's playback (own_echo)
			if (s.rx == RXC_OTHER && s.rx_echo && s.tx == TX_NONE)
				s.tx_end_seen = false;
			memcpy(s.term_lc, s.call_lc, DMR_LC_BYTES);
			s.term_ms = now;
			s.term_seen = true;
			stats.rx_end_term++;
			rx_end(now);
			s.view.rx_faded = false;
			TR_WHAT('k');
		}
		break;
	case DMR_BURST_VOICE:
		old_voice = s.bad_head;
		s.bad_head = false;
#if CONFIG_SFR
		if (sfr_both() && !sfrDedupVoice(&s.sfr_dd, b->voice_index % 6, now)) {
			if (s.rx != RXC_NONE)
				s.last_rx_ms = now;
			stats.rx_sfr_dup++;
#if CONFIG_SFR_DUALPATH_RX
			if (s.rx == RXC_PLAY && sfr_dualpath_rx())
				dual_other(b, now);
#endif
			TR_WHAT('d');
			break;
		}
#endif
		if (s.rx == RXC_NONE) {
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
			mi_gather(b, now, slot);
#endif
			rx_late_entry(b, now, slot);
			s.rx_voice_heard = s.rx != RXC_NONE;	// a late entry opens its call on voice
			phase_note(b, slot);
			break;
		}
		s.last_rx_ms = now;
		s.rx_voice_heard = true;
		phase_note(b, slot);
#if CONFIG_S6_CODEPLUG
		s6_skip_burst(b, now);
#endif
		if (b->lc_valid)
			rx_embedded(b, now);
		TR_WHAT('o');
		if (s.rx == RXC_PLAY && !old_voice)	// passed over as a burst lost on the air is
			rx_voice(b, now, slot);
		break;
	default:
		// Any other burst on the call's slot keeps the call (a PI header precedes the voice of a call too; bench
		// 2026-10-10: headers read late came as type 0, and eight of them outlast the fade time)
		if (s.rx != RXC_NONE && b->kind != DMR_BURST_IDLE)
			s.last_rx_ms = now;
		if (b->kind == DMR_BURST_PI_HEADER)
			rx_pi_header(b, now);
		if (b->kind >= DMR_BURST_CSBK && b->kind <= DMR_BURST_USBD && b->kind != DMR_BURST_IDLE) {
			s.last_data_ms = now;	// the view shows RX for it (data_receiving)
			s.data_seen = true;
			if (s.data_rx)
				s.data_rx(b, now, s.data_rx_ctx);
		}
		break;
	}
	// The call's color code and slot when the burst that started it (a late entry at A, simplex) didn't give them
	if (s.rx != RXC_NONE && b->kind == DMR_BURST_VOICE) {
		if (!s.rx_cc_known && cc_known(b)) {
			s.rx_cc_known = true;
			s.view.rx_cc = b->cc;
			s.dirty = true;
		}
		if (s.view.rx_ts == 0 && slot_known) {
			s.view.rx_ts = (uint8_t)b->ts;
			s.dirty = true;
		}
	}
}

// --- TX side ---

static void source_end(void)
{
	if (s.source && s.source->end)
		s.source->end(s.source->ctx);
	// The speech held for the next bursts goes out no more
	s.stage_n = s.tail_n = s.tail_at = 0;
	memset(s.stage, 0, sizeof(s.stage));
	memset(s.tail, 0, sizeof(s.tail));
}

static bool tx_put(uint8_t kind, uint8_t index, bool host_crc, const uint8_t *payload, uint8_t len);

#if CONFIG_SPDR
static bool tx_put_slot(uint8_t ts, uint8_t kind, uint8_t index, bool host_crc, const uint8_t *payload, uint8_t len);
#endif

// Whether this over fills both time slots: each period of 60 ms is two bursts
static bool both(void)
{
#if CONFIG_SPDR
	return s.tx_both;
#else
	return false;
#endif
}

// The over's end: terminator, then let the modem drain (tx_done)
static void tx_terminate(uint32_t now, uint32_t inflight)
{
	uint8_t full[DMR_LC_FULL_BYTES];

	dmr_lc_encode_full(s.tx_lc, DMR_RS_MASK_TERMINATOR, full);
#if CONFIG_SPDR
	if (both()) {
		// The end mark in both slots. Then the packet in slot 1, and slot 2 repeats its end mark beside it
		int n = s.tx_pkt_have ? 1 + DMR_CALL_SCHEME_PACKET_BURSTS : 1;

		for (int i = 0; i < n; i++) {
			if (i == 0)
				tx_put_slot(1, DMR_BURST_TERMINATOR_LC, 0, true, full, sizeof(full));
			else
				tx_put_slot(1, i == 1 ? DMR_BURST_DATA_HEADER : DMR_BURST_RATE_12_DATA, 0, true, &s.tx_pkt[12 * (i - 1)], 12);
			tx_put_slot(2, DMR_BURST_TERMINATOR_LC, 0, true, full, sizeof(full));
		}
		inflight = inflight / 2 + (uint32_t)(n - 1);
	} else
#endif
	for (int t = 0; t < DMR_CALL_TX_TERMINATORS; t++)
		tx_put(DMR_BURST_TERMINATOR_LC, 0, true, full, sizeof(full));
#if CONFIG_SPDR
	// S6: the over's data packet again after the terminator, the same bytes, whenever one was built: also when the
	// over ended before the packet at its start was out whole (the UV390 1.5.0, s6SpdrTxLastBurst)
	if (s.tx_scheme && s.tx_pkt_have && !both()) {
		for (int i = 0; i < DMR_CALL_SCHEME_PACKET_BURSTS; i++)
			tx_put(i == 0 ? DMR_BURST_DATA_HEADER : DMR_BURST_RATE_12_DATA, 0, true, &s.tx_pkt[12 * i], 12);
		inflight += DMR_CALL_SCHEME_PACKET_BURSTS;
	}
	s.tx_pkt_have = false;
	s.tx_start_at = s.tx_start_n = 0;
	dmrAesWipe(s.tx_pkt, sizeof(s.tx_pkt));
#endif
	s.modem->tx_end();
	source_end();
	s.view.tx_air = false;
	s.tx = TX_END;
	s.deadline = now + (inflight + DMR_CALL_TX_TERMINATORS) * VOICE_PERIOD_MS + DMR_CALL_TX_DONE_GUARD_MS;
	s.dirty = true;
}

static void data_end(uint8_t err);
static void wake_listen(bool listen);

// A wake-up or a data list goes out in one slot, whatever the over before it did
static void tx_one_slot(void)
{
#if CONFIG_SPDR
	s.tx_both = false;
	if (s.modem->tx_both != NULL)
		(void)s.modem->tx_both(false, s.cfg.rmo);
#endif
}

static void tx_deny(uint8_t err)
{
	if (s.data_active) {	// a burst list, not PTT: its owner hears about it, nothing is shown
		data_end(err);
		return;
	}
	stats.tx_denied++;
	if (s.tx == TX_WAKE || s.tx == TX_ON || s.tx == TX_END)
		s.modem->tx_abort();
	if (s.tx == TX_ON || s.tx == TX_END) {	// the bursts already sent are still echoed by the repeater
		s.tx_end_ms = s.now;
		s.tx_end_seen = true;
	}
	if (s.tx == TX_ON)
		source_end();
	s.view.tx_air = false;
	s.tx = s.ptt ? TX_DENIED : TX_NONE;
	s.view.tx_error = err;
	s.dirty = true;
}

static bool repeater_up(uint32_t now)
{
	return s.rpt_seen && !elapsed(now, s.rpt_last_ms, true, DMR_CALL_REPEATER_HOLD_MS);
}

// Our own over echoed by the repeater (the voice restarted after it dropped under us) doesn't make the channel busy
static bool voice_channel_busy(uint32_t now)
{
	bool call = s.rx != RXC_NONE && !(s.rx == RXC_OTHER && s.rx_echo);

#if CONFIG_SPDR
	// An over that fills both slots needs both free, whatever the Admit Criteria says. What the repeater
	// still sends of our own over is no call
	if (s.cfg.scheme != NULL && s.cfg.scheme->tx_both != NULL && s.cfg.scheme->tx_both(s.cfg.scheme_ctx)) {
		if (call)
			return true;
		for (int i = 0; i < 2; i++)
			if (!elapsed(now, s.slot_busy_ms[i], s.slot_busy_seen[i], DMR_CALL_LBT_DMO_MS))
				return true;
	}
#endif
	switch (s.cfg.access) {
	case DMR_ACCESS_POLITE_CC:
		return call;
	case DMR_ACCESS_POLITE_ALL:
		return call || !elapsed(now, s.last_any_ms, s.any_seen, DMR_CALL_LBT_DMO_MS);
	default:
		return false;
	}
}

// S6 (Admit Criteria): a PTT refused as busy is tried again once this says free
bool dmr_call_voice_free(uint32_t now)
{
	return !voice_channel_busy(now);
}

static uint32_t tx_inflight(void)
{
	uint32_t n = s.queued - s.started;
	uint8_t space = s.modem->tx_queue_space();

	if (s.queue_cap >= space && (uint32_t)(s.queue_cap - space) < n)
		n = (uint32_t)(s.queue_cap - space);	// a driver that doesn't report every TX slot
	return n;
}

static bool tx_put_slot(uint8_t ts, uint8_t kind, uint8_t index, bool host_crc, const uint8_t *payload, uint8_t len)
{
	dmr_tx_burst_t tb;

	memset(&tb, 0, sizeof(tb));
	tb.kind = kind;
	tb.voice_index = index;
	tb.host_crc = host_crc;
	tb.sync_override = tx_sync();
	tb.ts = ts;
	if (ts != 0 && !s.cfg.rmo)	// radio to radio, both slots: the sync says which one
		tb.sync_override = ts == 1 ? DMR_SYNC_TS1 : DMR_SYNC_TS2;
	tb.len = len;
	memcpy(tb.payload, payload, len);
	if (!s.modem->tx_queue(&tb))
		return false;
	s.queued++;
	s.tx_progress_ms = s.now;
	return true;
}

static bool tx_put(uint8_t kind, uint8_t index, bool host_crc, const uint8_t *payload, uint8_t len)
{
	return tx_put_slot(0, kind, index, host_crc, payload, len);
}

// What bursts B-E of the superframe about to start carry: the voice LC, or with a talker alias set, one alias LC in
// every other superframe (LC, header, LC, block 1, ... from the second superframe on, docs/spec/dmr-modem.md 4).
// Our GPS Info, when set, is one more LC at the end of that rotation (LC, GPS, LC, GPS ... without an alias).
// Given to the modem before burst A is queued: it takes a new embedded LC at the next burst A it sets up
static void tx_superframe_lc(void)
{
	uint8_t want = 0;

	if (s.tx_ta_n && (s.tx_sf & 1))
		want = (uint8_t)(1 + (s.tx_sf / 2) % s.tx_ta_n);
	if (want == s.tx_emb_cur)
		return;
	s.modem->set_embedded_lc(want ? s.tx_ta[want - 1] : s.tx_lc);
	s.tx_emb_cur = want;
	if (want && want - 1 == s.tx_gps_at)
		stats.tx_gps_lcs++;
	else if (want)
		stats.tx_alias_lcs++;
}

// After PTT was let go: the source still has a tail (an end tone) to send. A time-out ends the over at once
static bool tx_source_tail(void)
{
	return !s.tot_hit && s.source && s.source->busy && s.source->busy(s.source->ctx);
}

// At a superframe boundary after PTT was let go: whether the tail goes on first. A tail that doesn't end is cut after
// DMR_CALL_TX_TAIL_HOLDS boundaries
static bool tx_tail_hold(void)
{
	return s.tail_holds < DMR_CALL_TX_TAIL_HOLDS && tx_source_tail();
}

#if CONFIG_SPDR
static void source_mute(bool mute)
{
	if (s.source != NULL && s.source->mute != NULL)
		s.source->mute(mute, s.source->ctx);
}
#endif

// PTT release or the time-out: the call ends at the next superframe boundary and carries silence until then
static void tx_stop(void)
{
	if (s.stop_req)
		return;
	s.stop_req = true;
	s.view.tx_air = false;
	// What the encoder holds now was said before the release: it goes out in the rest of the superframe (none left
	// at its boundary), and nothing taken later does
	s.tail_n = s.tail_at = 0;
	if (s.tx == TX_ON && s.headers_left == 0 && s.voice_index != 0 && s.source && s.source->next) {
		unsigned room = (6u - s.voice_index) * DMR_AMBE_FRAMES_PER_BURST - s.stage_n;	// (15 at most: in both slots 12)

		while (s.tail_n < room && s.source->next(s.tail[s.tail_n], s.source->ctx))
			s.tail_n++;
	}
	if (RFOUNDRY_PACKET_MODEM && s.modem->tx_release != NULL)
		s.modem->tx_release();
}

#if CONFIG_DMR_AES
// Our PI header (docs/spec/dmr-voice.md 5.1): algorithm, 0x10, key ID, MI, then the destination ID (calls measured on
// air carried 00 00 01 to TG 1; unconfirmed whether it is the destination or a constant), the CRC masked 0x6969
static void tx_pi_header(uint8_t pi[12])
{
	uint32_t dst = s.tx_target_used.id & DMR_ID_MAX;

	pi[0] = s.cfg.tx_crypt_alg;
	pi[1] = 0x10;
	pi[2] = s.cfg.tx_crypt_key_id;
	pi[3] = (uint8_t)(s.tx_mi >> 24);
	pi[4] = (uint8_t)(s.tx_mi >> 16);
	pi[5] = (uint8_t)(s.tx_mi >> 8);
	pi[6] = (uint8_t)s.tx_mi;
	pi[7] = (uint8_t)(dst >> 16);
	pi[8] = (uint8_t)(dst >> 8);
	pi[9] = (uint8_t)dst;

	uint16_t crc = (uint16_t)(dmr_crc_ccitt(pi, 10) ^ DMR_CRC_MASK_PI);

	pi[10] = (uint8_t)(crc >> 8);
	pi[11] = (uint8_t)crc;
}
#endif

#if CONFIG_SPDR
// One burst of the start of a scheme's over: the extra headers, then P1 to P9. The key goes
// out in P7 and P9, with no data packet in P5 too, each with the countdown that says how long until the voice
// In both slots the voice goes out in blocks of 120 ms, and the modem is told later: 2 periods come to the same 240 ms
#define SCHEME_SOURCE_LEAD	4
#define SCHEME_SOURCE_LEAD_BOTH	2
static bool scheme_start_burst(uint8_t ts, char what, int at)
{
	if (what == 'H') {
		uint8_t full[DMR_LC_FULL_BYTES];

		dmr_lc_encode_full(s.tx_lc, DMR_RS_MASK_VOICE_HEADER, full);
		return tx_put_slot(ts, DMR_BURST_VOICE_LC_HEADER, 0, true, full, sizeof(full));
	}
	if (what == 'D')
		return tx_put_slot(ts, at == 2 ? DMR_BURST_DATA_HEADER : DMR_BURST_RATE_12_DATA, 0, true, &s.tx_pkt[12 * (at - 2)], 12);

	uint8_t pi[12];
	uint16_t crc;

	// The scheme's 10 bytes with the countdown, the PI header's standard check bytes
	memcpy(pi, s.tx_scheme_pi, 10);
	switch (what) {
	case '8': pi[1] = SPDR32_PI_480MS; break;	// slot 1's own
	case '6': pi[1] = SPDR32_PI_360MS; break;
	case '5': pi[1] = SPDR_PI_300MS; break;
	case '4': pi[1] = SPDR32_PI_240MS; break;
	case '3': pi[1] = SPDR_PI_180MS; break;
	case '2': pi[1] = SPDR32_PI_120MS; break;
	default: pi[1] = SPDR_PI_60MS; break;
	}
	crc = (uint16_t)(dmr_crc_ccitt(pi, 10) ^ DMR_CRC_MASK_PI);
	pi[10] = (uint8_t)(crc >> 8);
	pi[11] = (uint8_t)crc;
	if (!tx_put_slot(ts, DMR_BURST_PI_HEADER, 0, true, pi, sizeof(pi)))
		return false;
	stats.tx_pi_headers++;
	return true;
}

static bool tx_scheme_start(void)
{
	// Without and with a data packet. H the voice LC header; D the packet's burst; a digit: the PI header, the voice that many
	// periods of 60 ms after it (8b.4, 8b.16)
	static const char start[2][DMR_CALL_SCHEME_START + 1] = { "HHHH5H3H1", "HHDDDH3H1" };
	static const char start1[2][DMR_CALL_SCHEME_START + 1] = { "H8H6H4H2H", "H8DDD4H2H" };
	uint8_t lead = (uint8_t)(s.tx_start_n - DMR_CALL_SCHEME_START);

	if (s.stop_req && s.tx_start_at < lead)
		s.tx_start_at = lead;	// PTT is up already: nothing waits for the talk permit any more
	// The voice coder starts 4 bursts, 240 ms, before its first frames are taken, however long the start is: started with the
	// over, its line of coded frames would be full of old silence by then and all speech would come out that much later
	if (s.tx_start_n - s.tx_start_at == (both() ? SCHEME_SOURCE_LEAD_BOTH : SCHEME_SOURCE_LEAD) && !s.tx_source_on) {
		s.tx_source_on = true;
		if (s.source && s.source->begin)
			s.source->begin(s.source->ctx);
		if (s.tx_hold)
			source_mute(true);	// PTT was let go before
	}
	int at = s.tx_start_at - lead;
	int pkt = s.tx_pkt_have ? 1 : 0;
	bool ok;

	if (both()) {	// the caller has seen to the room for two
		ok = scheme_start_burst(1, at < 0 ? 'H' : start1[pkt][at], at) &&
		     scheme_start_burst(2, at < 0 ? 'H' : start[0][at], at);	// the packet is slot 1's
	} else {
		ok = scheme_start_burst(0, at < 0 ? 'H' : start[pkt][at], at);
	}
	if (ok)
		s.tx_start_at++;
	return ok;
}
#endif

// PTT was let go inside the start: a scheme's over still has two rounds of silence after it
static bool tx_scheme_short(void)
{
#if CONFIG_SPDR
	return s.tx_scheme && s.tx_crypt_n < 12;
#else
	return false;
#endif
}

#if CONFIG_SPDR
// An over in both slots: the 6 staged coder frames, 120 ms, as two bursts of each slot. The caller has seen to the room. False: the
// scheme can't take them, and nothing went out
static bool tx_block(void)
{
	uint8_t f[2 * DMR_AMBE_FRAMES_PER_BURST][8], out[2][2][DMR_VOICE_BYTES];
	bool ok;

	for (int i = 0; i < 2 * DMR_AMBE_FRAMES_PER_BURST; i++)
		memcpy(f[i], s.stage[i], 8);
	ok = s.cfg.scheme != NULL && s.cfg.scheme->tx_block != NULL &&
	     s.cfg.scheme->tx_block(f[0], s.tx_crypt_n / 6, (uint8_t)(s.voice_index / 2), out[0], out[1], s.cfg.scheme_ctx);
	dmrAesWipe(f, sizeof(f));
	s.stage_n = 0;
	memset(s.stage, 0, sizeof(s.stage));
	for (uint8_t b = 0; ok && b < 2; b++)
		for (uint8_t ts = 1; ok && ts <= 2; ts++)
			ok = tx_put_slot(ts, DMR_BURST_VOICE, (uint8_t)(s.voice_index + b), false, out[ts - 1][b], DMR_VOICE_BYTES);
	s.tx_crypt_n += 2;
	if (s.voice_index == 0 && s.tx_sf < 255)
		s.tx_sf++;
	if (s.voice_index == 0 && s.stop_req)
		s.tail_holds++;
	s.voice_index = (uint8_t)((s.voice_index + 2) % 6);
	return ok;
}
#endif

// At most TX_FILL_MAX bursts a pass: so the loop always ends
#define TX_FILL_MAX	32

static void tx_fill(uint32_t now)
{
	for (int n = 0; n < TX_FILL_MAX && s.tx == TX_ON; n++) {
		uint32_t inflight = tx_inflight();

		if (inflight >= (s.cfg.tx_ahead ? s.cfg.tx_ahead : DMR_CALL_TX_MAX_INFLIGHT) * (both() ? 2u : 1u) || s.modem->tx_queue_space() == 0)
			return;
#if CONFIG_SPDR
		// Both slots: two bursts at a time in the start, then a block of four. No more is ahead than in one slot, 240 ms
		if (both() && (inflight > (s.tx_start_at < s.tx_start_n ? BOTH_AHEAD - 2u : BOTH_AHEAD - 4u) || s.modem->tx_queue_space() < 4))
			return;
#endif
#if CONFIG_SPDR
		if (s.tx_start_at < s.tx_start_n) {
			if (!tx_scheme_start())
				return;
			continue;
		}
#endif
		if (s.headers_left) {
			uint8_t full[DMR_LC_FULL_BYTES];

			dmr_lc_encode_full(s.tx_lc, DMR_RS_MASK_VOICE_HEADER, full);
			if (!tx_put(DMR_BURST_VOICE_LC_HEADER, 0, true, full, sizeof(full)))
				return;
			s.headers_left--;
			continue;
		}
#if CONFIG_DMR_AES
		if (s.tx_pi) {
			uint8_t pi[12];

			tx_pi_header(pi);
			if (!tx_put(DMR_BURST_PI_HEADER, 0, true, pi, sizeof(pi)))
				return;
			s.tx_pi = false;
			stats.tx_pi_headers++;
			continue;
		}
#endif
		if (s.stop_req && s.voice_index == 0 && !tx_scheme_short() && !tx_tail_hold()) {
			tx_terminate(now, inflight);	// superframe boundary
			return;
		}
		// Once the call is ending, what the encoder held at the release, then silence: nothing said after it goes out.
		// A source with a tail to send (an end tone, tx_tail_hold) is read on to the end: it mutes the mic after it
		const uint8_t want = both() ? 2 * DMR_AMBE_FRAMES_PER_BURST : DMR_AMBE_FRAMES_PER_BURST;
		while (s.stop_req && s.stage_n < want && s.tail_at < s.tail_n)
			memcpy(s.stage[s.stage_n++], s.tail[s.tail_at++], DMR_AMBE_FRAME_BYTES);
		if (s.stop_req && !s.tail_read && tx_source_tail())
			s.tail_read = true;
		bool from_source = !s.stop_req || s.tail_read;
		while (from_source && s.stage_n < want && s.source && s.source->next &&
		       s.source->next(s.stage[s.stage_n], s.source->ctx))
			s.stage_n++;
		if (from_source && s.stage_n < want && inflight > (both() ? 2u : 1u))
			return;	// not due yet: wait for the encoder
		while (s.stage_n < want) {
#if CONFIG_SPDR
			memcpy(s.stage[s.stage_n++], both() ? silence_32 : dmr_ambe_silence, DMR_AMBE_FRAME_BYTES);
#else
			memcpy(s.stage[s.stage_n++], dmr_ambe_silence, DMR_AMBE_FRAME_BYTES);
#endif
			if (!s.stop_req)
				s.view.tx_underruns++;
		}

		if (s.voice_index == 0)
			tx_superframe_lc();

#if CONFIG_SPDR
		if (both()) {
			if (!tx_block()) {
				tx_deny(DMR_TX_ERR_CRYPT);
				return;
			}
			continue;
		}
#endif
		uint8_t v[DMR_VOICE_BYTES];

		memcpy(v, s.stage, DMR_VOICE_BYTES);
#if CONFIG_SPDR
		if (s.tx_scheme) {
			if (s.cfg.scheme == NULL || !s.cfg.scheme->tx_voice(v, s.tx_crypt_n / 6, s.voice_index, s.cfg.scheme_ctx)) {
				// The scheme can't take the burst (its key went away, the over ran too long): the over ends here,
				// with nothing sent as it came
				dmrAesWipe(v, sizeof(v));
				tx_deny(DMR_TX_ERR_CRYPT);
				return;
			}
		} else
#endif
#if CONFIG_DMR_AES
		if (s.tx_crypt) {
			struct dmr_crypt_pos pos = { .alg = s.cfg.tx_crypt_alg, .key_id = s.cfg.tx_crypt_key_id,
						     .mi = s.tx_mi, .superframe = s.tx_crypt_n / 6,
						     .voice_index = s.voice_index };

			if (!s.cfg.crypt || !s.cfg.crypt(v, &pos, true, s.cfg.crypt_ctx)) {
				// The key went away under the over: it ends here. Never the voice in the clear, and never silence
				// that lets the user talk on unheard
				s.view.caller.crypt_ok = false;
#if CONFIG_S6_CODEPLUG
				dmrAesWipe(v, sizeof(v));
#endif
				tx_deny(DMR_TX_ERR_CRYPT);
				return;
			}
		} else
#endif
		if (s.cfg.privacy && (s.cfg.tx_svc & DMR_SVC_PRIVACY)) {
			s.cfg.privacy(v, s.voice_index, true, s.cfg.privacy_ctx);
		}
		if (!tx_put(DMR_BURST_VOICE, s.voice_index, false, v, DMR_VOICE_BYTES))
			return;	// keep the staged frames for the next try
#if CONFIG_DMR_AES
		s.tx_crypt_n++;
#endif
		s.stage_n = 0;
		memset(s.stage, 0, sizeof(s.stage));
		if (s.voice_index == 0 && s.tx_sf < 255)
			s.tx_sf++;
		if (s.voice_index == 0 && s.stop_req)
			s.tail_holds++;		// a superframe sent for the source's tail (tx_tail_hold)
		s.voice_index = (uint8_t)((s.voice_index + 1) % 6);
	}
}

#if CONFIG_SPDR
// The start of the channel scheme's over (its LC and PI header), made once a press: before the repeater is woken, since
// the wake-up carries the over's encrypted source, or else before the first burst. False: refused, nothing may go out
static bool scheme_prepare(const dmr_target_t *t)
{
	if (s.scheme_ready && s.scheme_target.id == t->id && s.scheme_target.private_call == t->private_call)
		return true;
	s.scheme_ready = s.cfg.scheme->tx_start != NULL && s.cfg.scheme->tx_voice != NULL &&
			 s.cfg.scheme->tx_start(t->id & DMR_ID_MAX, t->private_call, (s.cfg.tx_svc & DMR_SVC_EMERGENCY) != 0,
						s.cfg.own_id & DMR_ID_MAX, s.scheme_lc, s.scheme_pi, s.cfg.scheme_ctx);
	s.scheme_made = s.scheme_made || s.scheme_ready;
	s.scheme_target = *t;
	return s.scheme_ready;
}

// No over is on its way or on the air any more, however it ended: the scheme erases what is secret of it.
// The packet after the end mark is with the modem by then, encrypted
static void scheme_forget(void)
{
	if (!s.scheme_made || s.tx == TX_ACCESS || s.tx == TX_PERMIT || s.tx == TX_WAKE || s.tx == TX_WAKE_LISTEN || s.tx == TX_ON)
		return;
	s.scheme_made = s.scheme_ready = false;
	s.tx_pkt_have = false;
	dmrAesWipe(s.tx_pkt, sizeof(s.tx_pkt));
	if (s.cfg.scheme != NULL && s.cfg.scheme->tx_end != NULL)
		s.cfg.scheme->tx_end(s.cfg.scheme_ctx);
}
#endif

static void tx_start_voice(uint32_t now)
{
	wake_listen(false);	// listened through the slot verify (slot_unverified): back to the transmit set-up
	rx_end(now);	// keying over a call (impolite): it ends here, and its caller becomes the reply target

	dmr_target_t t = effective_target(now);
	dmr_lc_t l = {
		.flco = t.private_call ? DMR_FLCO_UNIT_VOICE : DMR_FLCO_GROUP_VOICE,
		.fid = s.cfg.tx_fid,
		.svc = s.cfg.tx_svc,
		.dst = t.id & DMR_ID_MAX,
		.src = s.cfg.own_id & DMR_ID_MAX,
	};
	dmr_timing_t timing;

	if (s.cfg.rmo)
		timing = DMR_TIMING_ALIGNED;
	else	// DMO: answer in step with a station just heard, else on our own timing
		timing = dmo_timing(now, DMR_CALL_ALIGN_MS);
	// Our own check is done; through a repeater the modem must not refuse because of the hang time (gotcha 1.8). An
	// SFR's hang (idle bursts on its outbound slot) is the same
	dmr_access_t access = s.cfg.rmo || sfr_user() ? DMR_ACCESS_IMPOLITE : s.cfg.access;

	// Whether the over is encrypted, and its MI, before anything goes out: an over that must be and can't be is
	// refused here, by the layer that builds the bursts
#if CONFIG_DMR_AES
	bool crypt = s.cfg.tx_crypt_alg != 0 && s.cfg.crypt != NULL && s.cfg.crypt_mi != NULL;
	uint32_t mi = crypt ? s.cfg.crypt_mi(now, s.cfg.crypt_ctx) : 0;

	if (crypt && mi == 0)
		crypt = false;	// no MI to use (dmr_crypt_mi_fn): never one the receiver could share with another over
#else
	bool crypt = false;
#endif
#if CONFIG_SPDR
	// S6: a channel with a scheme. The over is the scheme's or there is none: never a DMR over in its place
	bool scheme = s.cfg.scheme != NULL;

	if (scheme) {
		crypt = false;
		if (!scheme_prepare(&t)) {
			tx_deny(DMR_TX_ERR_CRYPT);
			return;
		}
	} else
#endif
	if ((s.cfg.tx_crypt_required || s.cfg.tx_crypt_alg != 0) && !crypt) {
		tx_deny(DMR_TX_ERR_CRYPT);
		return;
	}
#if CONFIG_DMR_AES
	if (s.modem->set_burst_f != NULL) {
		// An encrypted over repeats its ALG / key ID in every burst F, as measured on air: a receiver reads it there
		// (a receiver of another make played the first superframe and then noise without it). Given before
		// tx_begin, which sets it up
		uint32_t f = dmrFecPrivacyField(s.cfg.tx_crypt_alg, s.cfg.tx_crypt_key_id);
		uint8_t field[4] = { (uint8_t)(f >> 24), (uint8_t)(f >> 16), (uint8_t)(f >> 8), (uint8_t)f };

		s.modem->set_burst_f(crypt ? field : NULL);
	}
#endif
#if CONFIG_SPDR
	s.tx_both = scheme && s.cfg.scheme->tx_both != NULL && s.cfg.scheme->tx_both(s.cfg.scheme_ctx);
	if (s.tx_both && !s.cfg.rmo)
		timing = DMR_TIMING_OWN;	// both slots are ours
	if (s.modem->tx_both != NULL ? !s.modem->tx_both(s.tx_both, s.cfg.rmo) : s.tx_both) {
		tx_deny(DMR_TX_ERR_REJECTED);
		return;
	}
#endif
	if (!s.modem->tx_begin(timing, both() ? 1 : (int8_t)s.cfg.ts, access)) {
		tx_one_slot();	// a modem left set for both slots hears nothing
		tx_deny(DMR_TX_ERR_REJECTED);
		return;
	}
	// The repeater's outbound heard between our bursts: a drop under our over is seen (DMR_CALL_TX_DROP_MS)
	// A modem that hears the repeater only at times between our bursts listens for its RC, but the over doesn't
	// count on hearing it (tx_listen_gaps)
	s.tx_listening = tx_listen_on && !both() && s.cfg.rmo && s.modem->tx_listen_split != NULL && s.modem->tx_listen_split() &&
			 !s.modem->tx_listen_gaps;
	s.tx_heard_ms = now;	// the drop check's reference until the repeater is heard
	dmr_lc_pack(&l, s.tx_lc);
#if CONFIG_SPDR
	if (scheme)
		memcpy(s.tx_lc, s.scheme_lc, DMR_LC_BYTES);
#endif
	s.modem->set_embedded_lc(s.tx_lc);
	s.tx_emb_cur = 0;
	s.tx_sf = 0;
	s.tx_ta_n = 0;
	// S6: the only place our alias or position enters an over's embedded LC. With the TX switches off (a radio that
	// shows what it receives and never sends its own) nothing is queued here, whatever cfg and set_tx_gps hold
#if CONFIG_DMR_TALKER_ALIAS && CONFIG_DMR_TALKER_ALIAS_TX
	s.tx_ta_n = (uint8_t)dmr_ta_encode(s.cfg.tx_alias, s.cfg.tx_alias_format, s.tx_ta);
#endif
	s.tx_gps_at = 0xFF;
#if CONFIG_DMR_GPS && CONFIG_DMR_GPS_TX
	// Not on an encrypted over: the embedded LC is sent in the clear, as in
	// every DMR call. S6 sends the position there as well when CONFIG_DMR_GPS_TX_AES says so
	if (s.tx_gps_set && (!crypt || CONFIG_DMR_GPS_TX_AES)) {
		dmr_gps_encode(&s.tx_gps, s.tx_ta[s.tx_ta_n]);
		s.tx_gps_at = s.tx_ta_n++;
	}
#endif
#if CONFIG_SPDR
	s.tx_scheme = scheme;
	if (scheme) {
		// One constant LC for the whole over: no alias, no position in its place
		s.tx_ta_n = 0;
		s.tx_gps_at = 0xFF;
		memcpy(s.tx_scheme_pi, s.scheme_pi, sizeof(s.tx_scheme_pi));
		s.scheme_ready = false;	// this over's: the next press makes its own
	}
#endif
	s.queue_cap = s.modem->tx_queue_space();
	s.headers_left = DMR_CALL_TX_HEADERS;
#if CONFIG_SPDR
	// S6: a scheme's over has its own start (tx_scheme_start), as long with a data packet as without one
	s.tx_pkt_have = scheme && s.cfg.scheme->tx_packet != NULL && s.cfg.scheme->tx_packet(s.tx_pkt, s.cfg.scheme_ctx);
	s.tx_start_at = 0;
	s.tx_source_on = false;
	s.tx_start_n = scheme ? (uint8_t)(s.scheme_lead + DMR_CALL_SCHEME_START) : 0;
	if (scheme)
		s.headers_left = 0;
#endif
#if CONFIG_DMR_AES
	s.tx_crypt = crypt;
	s.tx_pi = crypt;
	s.tx_mi = mi;
	s.tx_crypt_n = 0;
#endif
	s.voice_index = 0;
	s.queued = s.started = 0;
	s.view.tx_air = false;
	s.stop_req = false;
#if CONFIG_SPDR
	s.tx_hold = false;
#endif
	s.view.tx_released = false;
	s.tot_hit = false;
	s.tail_holds = 0;
	s.tail_n = s.tail_at = 0;	// a cease (rc_cease) ends the over without tx_stop
	s.tail_read = false;
	s.ceased = false;
	s.rc_cease_ms = 0;
	s.stage_n = 0;
	s.tx = TX_ON;
	stats.tx_calls++;
	if (!s.tot_goes_on)	// woken again under the call: one press has one time-out
		s.tx_start_ms = now;
	s.tot_goes_on = false;
	s.tx_progress_ms = now;
	s.tx_target_used = t;
	s.view.tx_error = DMR_TX_OK;

	dmr_caller_t *c = &s.view.caller;
	memset(c, 0, sizeof(*c));
	c->src = l.src;
	c->dst = l.dst;
	c->group = !t.private_call;
	c->fid = l.fid;
	c->svc = l.svc;
	c->encrypted = (l.svc & DMR_SVC_PRIVACY) != 0;
	c->emergency = (l.svc & DMR_SVC_EMERGENCY) != 0;
	c->crypt_ok = crypt;
#if CONFIG_SPDR
	if (scheme) {
		c->fid = s.scheme_lc[1];	// for our own screen; the IDs above are the true ones, the air has the scheme's
		c->encrypted = true;
		c->crypt_ok = true;	// S6 key icon: the over is the scheme's from its first burst, or nothing is sent
	}
#endif
	s.view.call_start_ms = now;
	s.dirty = true;

#if CONFIG_SPDR
	if (!scheme)	// (a scheme's: tx_scheme_start)
#endif
	if (s.source && s.source->begin)
		s.source->begin(s.source->ctx);
	tx_fill(now);
}

static void wake_listen(bool listen)
{
	if (s.wake_listening != listen) {
		s.wake_listening = listen;
		if (RFOUNDRY_PACKET_MODEM && wake_listen_fn != NULL)
			wake_listen_fn(listen);
	}
}

static void tx_wakeup(uint32_t now)
{
	wake_listen(false);
	s.slot_waiting = false;
	uint8_t csbk[12];

	uint32_t src = s.cfg.own_id;
#if CONFIG_SPDR
	if (s.cfg.scheme != NULL) {
		// The over's encrypted source, never our ID; a data list has no business here
		dmr_target_t t = effective_target(now);

		if (s.data_active || !scheme_prepare(&t)) {
			tx_deny(DMR_TX_ERR_CRYPT);
			return;
		}
		src = (uint32_t)s.scheme_lc[6] << 16 | (uint32_t)s.scheme_lc[7] << 8 | s.scheme_lc[8];
	}
#endif
	dmr_csbk_bs_activation(src, csbk);
	// Our own timing: no repeater is heard, so there is nothing to align to. On the timing the modem last had (a
	// repeater that just dropped), the HR_C6000 sent nothing at all: no repeater left for its passive timing to follow
	tx_one_slot();
	if (!s.modem->tx_begin(DMR_TIMING_OWN, (int8_t)s.cfg.ts, DMR_ACCESS_IMPOLITE)) {
		tx_deny(DMR_TX_ERR_REJECTED);
		return;
	}
	s.queue_cap = s.modem->tx_queue_space();
	s.queued = s.started = 0;
	// The same burst several times, 60 ms apart (each goes in our slot)
	for (int i = 0; i < DMR_CALL_WAKEUP_BURSTS && s.modem->tx_queue_space() > 0; i++)
		tx_put(DMR_BURST_CSBK, 0, true, csbk, sizeof(csbk));
	s.modem->tx_end();
	s.wake_tries++;
	s.view.wake_sent++;
	s.wake_sent_ms = now;
	s.tx = TX_WAKE;
	s.deadline = now + DMR_CALL_TX_DONE_GUARD_MS;
	s.dirty = true;
}

static void tx_start_data(uint32_t now);
static void tx_access(uint32_t now);

// Through a repeater, a voice start the modem gave up before its first burst (no slot timing: the repeater dropped as
// we keyed in its hang, or the outbound was never heard) wakes the repeater again, once per key-up, instead of being
// refused (issue 524)
static bool tx_rewake(uint32_t now)
{
	bool dropped = s.drop_wait && s.tx == TX_END;	// the over ended when the repeater dropped under it

	if (!s.cfg.rmo || !(s.tx == TX_ON || dropped) || (s.started != 0 && !dropped) || s.rewoken || !s.ptt)
		return false;
	s.rewoken = true;
	s.tot_goes_on = dropped;
	s.drop_wait = false;
	s.wake_tries = 0;	// a whole wake-up, not what is left of the one at PTT
	if (!dropped)
		source_end();
	s.rpt_seen = false;
	tick_alt = 0;
	s.tx = TX_ACCESS;
	s.dirty = true;
	tx_access(now);
	return true;
}

// Through a repeater an aligned start before the modem has settled the outbound's slot numbering can go out on the
// other slot, so it waits, and a modem that never settles it is denied rather than sent on a guess. It waits
// listening: a board whose tx() leaves the receiver deaf (dmr_wake_listen) heard no outbound to settle it from, and
// the repeater, unheard, then counted as dropped and took a wake-up. True: hold (or denied just now)
static bool slot_unverified(uint32_t now)
{
	if (!s.cfg.rmo || !RFOUNDRY_PACKET_MODEM || s.modem->slot_verified == NULL || s.modem->slot_verified()) {
		s.slot_waiting = false;
		return false;
	}
	if (!s.slot_waiting) {
		s.slot_waiting = true;
		s.slot_wait_ms = now;
	}
	if (elapsed(now, s.slot_wait_ms, true, DMR_CALL_SLOT_VERIFY_MS)) {
		s.slot_waiting = false;
		s.wake_listening = false;
		tx_deny(DMR_TX_ERR_NO_REPEATER);
	} else if (!s.wake_listening && RFOUNDRY_PACKET_MODEM && wake_listen_fn != NULL) {
		wake_listen(true);
		// Keyed deaf, the chip lost the outbound and does not look for it again by itself (600 ms unheard); after a
		// wake-up burst its return to receive does
		if (s.modem->rx_restart != NULL)
			s.modem->rx_restart();
	}
	return true;
}

// On a board keyed deaf (dmr_wake_listen) the repeater counts as up through a slot verify that listens: the receiver,
// just back, takes 200-380 ms to hear the outbound again, longer than DMR_CALL_REPEATER_HOLD_MS. Up at key-up, or
// echoing our own over that just ended (deaf through that over, the radio has not heard the repeater since). Not
// heard within a wake-up's listen, it is woken
static bool access_repeater_up(uint32_t now)
{
	if (repeater_up(now))
		return true;
	if (!RFOUNDRY_PACKET_MODEM || wake_listen_fn == NULL)
		return false;
	if (s.slot_waiting)
		return s.wake_listening && !elapsed(now, s.slot_wait_ms, true, DMR_CALL_WAKEUP_LISTEN_MS);
	return !s.drop_wait && !elapsed(now, s.tx_end_ms, s.tx_end_seen, DMR_CALL_OWN_ECHO_MS);
}

static void tx_access(uint32_t now)
{
	if (s.data_active) {	// the list's owner did the listen before talk
		if (s.cfg.rmo && !access_repeater_up(now)) {
			s.slot_waiting = false;
			tx_wakeup(now);	// the repeater dropped while the list waited for the slot: wake it, as voice does
		} else if (!slot_unverified(now)) {
			tx_start_data(now);
		}
		return;
	}
	if (voice_channel_busy(now)) {
		if (elapsed(now, s.tx_since, true, s.cfg.access_wait_ms))
			tx_deny(DMR_TX_ERR_BUSY);
		return;
	}
	if (s.cfg.rmo && !access_repeater_up(now)) {
		s.slot_waiting = false;
		tx_wakeup(now);
	} else if (slot_unverified(now)) {
		return;
	} else if (s.cfg.permit_hold_ms != 0 && !s.permit_done) {
		s.tx = TX_PERMIT;	// admitted: the talk permit sounds now, while we still receive
		s.permit_ms = now;
		s.permit_done = true;
		s.view.permit_seq++;
		s.dirty = true;
	} else {
		tx_start_voice(now);
	}
}

// --- Data TX: a burst list from the data service, one burst per frame on our slot (dmr-modem.md 2.6) ---

static void data_end(uint8_t err)
{
	if (transmitting())
		s.modem->tx_abort();
	dmr_data_source_t d = s.data;

	s.data_active = false;
	s.data_staged = false;
	s.tx = TX_NONE;
	s.wake_listening = false;
	s.dirty = true;
	TR_TX(d.tag, true, err, s.now - s.tx_since);
	if (d.done)
		d.done(err, d.ctx);
	if (s.ptt)
		s.ptt_seen = false;	// PTT pressed during the list: handled at this poll's PTT check
}

static void tx_data_fill(uint32_t now)
{
	for (int n = 0; n < TX_FILL_MAX && s.tx == TX_DATA && s.modem->tx_queue_space() > 0; n++) {
		if (!s.data_staged) {
			if (!s.data.next || !s.data.next(&s.data_stage, s.data.ctx)) {
				s.modem->tx_end();
				s.tx = TX_DATA_END;
				s.deadline = now + (tx_inflight() + 1u) * VOICE_PERIOD_MS + DMR_CALL_TX_DONE_GUARD_MS;
				s.dirty = true;
				return;
			}
			s.data_staged = true;
		}
		if (s.data_stage.sync_override == DMR_SYNC_NONE)
			s.data_stage.sync_override = tx_sync();
		if (!s.modem->tx_queue(&s.data_stage))
			return;	// kept staged for the next poll
		s.data_staged = false;
		s.queued++;
	}
}

static void tx_start_data(uint32_t now)
{
	dmr_timing_t timing;

	wake_listen(false);

	if (s.cfg.rmo)
		timing = DMR_TIMING_ALIGNED;
	else	// DMO: in step with a station just heard (an ACK to its data), else on our own timing. The modem keeps the
		// slot timing of a reception only briefly (the HR_C6000 engine: 390 ms), so not DMR_CALL_ALIGN_MS here: an
		// aligned start after that waits for a slot that never comes and is refused (found by dmrDataChainTest)
		timing = dmo_timing(now, DMR_CALL_DATA_ALIGN_MS);
	tx_one_slot();
	if (!s.modem->tx_begin(timing, (int8_t)s.cfg.ts, DMR_ACCESS_IMPOLITE)) {
		tx_deny(DMR_TX_ERR_REJECTED);
		return;
	}
	s.queue_cap = s.modem->tx_queue_space();
	s.queued = s.started = 0;
	s.view.tx_released = false;
	s.tx_listening = false;	// not the last voice over's: no repeater burst comes between ours, its slot numbers count
	s.tx = TX_DATA;
	s.deadline = now + DMR_CALL_DATA_TIMEOUT_MS + (uint32_t)s.data.count * VOICE_PERIOD_MS;
	s.dirty = true;
	tx_data_fill(now);
}

// The modem's driver found its chip not answering and is restarting it: nothing it is given would go on the air
static bool modem_fault(void)
{
	dmr_modem_health_t h;

	if (s.modem == NULL || s.modem->health == NULL)
		return false;
	memset(&h, 0, sizeof h);
	s.modem->health(&h);
	return h.fault;
}

bool dmr_call_modem_fault(void)
{
	return modem_fault();
}

static void tx_ptt_pressed(uint32_t now)
{
#if CONFIG_SPDR
	if (s.tx == TX_ON && s.tx_hold && !s.stop_req) {
		s.tx_hold = false;	// S6: pressed again inside the hold: one over, the microphone open again
		source_mute(false);
		s.dirty = true;
		return;
	}
#endif
	if (s.tx != TX_NONE)
		return;		// a transmission is ending: tx_finished() restarts if PTT is still held
	s.view.tx_released = false;	// a new transmission: access, a wake-up or a permit wait are not the last one's tail
	if (!s.modem || !s.running || !s.configured) {
		s.tx = TX_DENIED;
		s.view.tx_error = DMR_TX_ERR_NO_MODEM;
		s.dirty = true;
		return;
	}
	if (modem_fault()) {
		s.tx = TX_DENIED;
		s.view.tx_error = DMR_TX_ERR_MODEM_FAULT;
		s.dirty = true;
		return;
	}
	s.view.tx_error = DMR_TX_OK;
#if CONFIG_SPDR
	s.scheme_ready = false;
#endif
	s.tx_since = now;
	s.wake_tries = 0;
	s.rewoken = false;
	s.tot_goes_on = false;
	s.drop_wait = false;
	s.permit_done = false;
	s.view.tx_air = false;
	s.slot_waiting = false;
	s.tx = TX_ACCESS;
	s.dirty = true;
	tx_access(now);
}

static void tx_ptt_released(void)
{
	switch (s.tx) {
	case TX_ACCESS:
		if (s.data_active)
			break;	// a burst list waiting for its slot, not PTT's: it goes on
		/* fall through */
	case TX_PERMIT:
	case TX_DENIED:
		s.tx = TX_NONE;
		s.wake_listening = false;	// listening in the slot verify: the transmitter comes off with the phase (radio_sm)
		break;
	case TX_WAKE:
	case TX_WAKE_LISTEN:
		break;		// a short press still wakes the repeater, as other radios do; tx_poll ends it once up
	case TX_ON:
#if CONFIG_SPDR
		// S6, as the UV390 on an SPDR channel (its s6_ptt.h, S6_PTT_HOLD_MS): a release does not end the over at once.
		// The microphone is muted from now until the over ends; PTT again inside the hold: the same over goes on
		// (no new key-up, headers or key check at the other radio). Not after a time-out
		if (s.tx_scheme && !s.stop_req) {
			s.tx_hold = true;
			s.tx_hold_ms = s.now;
			source_mute(true);
			break;
		}
#endif
		tx_stop();
		s.view.tx_released = true;
		break;
	default:
		break;
	}
	s.dirty = true;
}

static void tx_finished(uint32_t now)
{
	s.tx = TX_NONE;
	s.tx_end_ms = now;
	s.tx_end_seen = true;
#if CONFIG_S6_CODEPLUG
	if (s.rx == RXC_OTHER && s.rx_echo)
		s.s6_skip = S6_RXF_SKIP_LATE;	// our own ID heard while we sent: from here as a late entry
#endif
	set_reply(s.tx_target_used, now);
	s.last_call_end_ms = now;
	s.call_end_seen = true;
	s.rx_cut = false;	// a reply with headers after our over is a new call, not the one before resumed
	s.rx_sync_cut = false;
	s.dirty = true;
	if (s.tot_hit || s.ceased) {
		s.tx = s.ptt ? TX_DENIED : TX_NONE;
		s.view.tx_error = s.ceased ? DMR_TX_ERR_CEASED : DMR_TX_ERR_TIMEOUT;
	} else if (s.ptt) {
		tx_ptt_pressed(now);	// pressed again while the last one was ending
	}
}

static void tx_poll(uint32_t now)
{
	switch (s.tx) {
	case TX_ACCESS:
		tx_access(now);
		break;
	case TX_WAKE:
		if (!before(now, s.deadline)) {	// tx_done never came: listen anyway
			wake_listen(true);
			s.tx = TX_WAKE_LISTEN;
			s.deadline = now + DMR_CALL_WAKEUP_LISTEN_MS;
		}
		break;
	case TX_WAKE_LISTEN:
		if (s.rpt_seen && (int32_t)(s.rpt_last_ms - s.wake_sent_ms) >= 0 && repeater_up(now)) {
			s.dirty = true;
			if (!s.ptt && !s.data_active) {
				s.tx = TX_NONE;	// PTT let go during the wake-up: the repeater is up, nothing more to send
				s.view.wake_admits++;	// but the user hears that it would have gone through
				s.wake_listening = false;	// the transmitter comes off with the phase (radio_sm), not keyed again
				break;
			}
			// Here, while the receiver is still on: the transmit set-up that wake_listen(false) restores can be deaf
			if (slot_unverified(now))
				break;
			wake_listen(false);
			s.tx = TX_ACCESS;
			tx_access(now);
		} else if (!before(now, s.deadline)) {
			uint8_t tries = s.cfg.wakeup_attempts ? s.cfg.wakeup_attempts : DMR_CALL_WAKEUP_ATTEMPTS;

			if (s.wake_tries < tries)
				tx_wakeup(now);
			else {
				s.wake_listening = false;	// as when the repeater answers a short press
				tx_deny(DMR_TX_ERR_NO_REPEATER);
			}
		}
		break;
	case TX_PERMIT: {
		uint32_t held = now - s.permit_ms;

		if (voice_channel_busy(now) || (s.cfg.rmo && !repeater_up(now))) {
			// A call began in the hold: access again, as if it had been there at PTT (through a repeater the key-up
			// is impolite, so it would go over the call). A new permit plays once the channel is free. The hold can
			// outlast DMR_CALL_REPEATER_HOLD_MS: a repeater that dropped in it is woken again, not keyed blind
			s.tx = TX_ACCESS;
			s.permit_done = false;
			s.dirty = true;
			tx_access(now);
		} else if (held >= DMR_CALL_PERMIT_MAX_MS ||
		    (held >= s.cfg.permit_hold_ms && !(s.cfg.permit_busy != NULL && s.cfg.permit_busy())))
			tx_start_voice(now);
		break;
	}
	case TX_ON: {
		// PTT release and the time-out end the call at a superframe boundary, which only a modem that sends bursts
		// reaches: one without slot timing would hold us here, keyed, for good. Through a repeater, before the first
		// slot, the modem's own aligned-start timeout (1.5 s and a tick) must come first, so its refusal wakes the
		// repeater (tx_rewake): with an encoder slow to start, the last burst queued is the headers at the start
		uint32_t stall_ms = DMR_CALL_TX_STALL_MS;

		// Listening through a repeater, no burst of its for DMR_CALL_TX_DROP_MS while our voice goes out: it dropped
		// as we keyed (its hang ended, issue 538) and takes nothing but a wake-up now. End the over, wake it (at
		// DMR_EV_TX_DONE, tx_rewake), start again; once per key-up, as tx_rewake. Ended with its terminator, not
		// aborted: the HR_C5000's first burst after a voice burst cut short went out with a payload no receiver
		// decoded, and the wake-up's CSBK was lost
		// The same before our first burst: an aligned start waits for the repeater's slot, and a repeater that dropped
		// as we keyed (its last bursts taken as the answer to our wake-up) gives none. Wake it again then, not at the
		// modem's own timeout (1.5 s, longer than a short key-up). Later than under the over: after our wake-up the
		// HR_C5000 at times hears nothing of a repeater that is up until the modem searches again (every 240 ms), and
		// woken again at 240 ms, the repeater that had answered got a second wake-up and our voice came 0.7 s late
		if (s.tx_listening && s.started == 0 && !s.rewoken && s.ptt &&
		    elapsed(now, s.tx_heard_ms, true, DMR_CALL_TX_START_DROP_MS)) {
			stats.tx_rpt_drops++;
			s.modem->tx_abort();
			if (tx_rewake(now))
				break;
		}
		if (s.tx_listening && s.started != 0 && !s.rewoken && s.ptt && !s.stop_req &&
		    elapsed(now, s.tx_heard_ms, true, DMR_CALL_TX_DROP_MS)) {
			stats.tx_rpt_drops++;
			s.tx_end_ms = now;	// what the repeater sends from our ID next is this over's echo (rx_accept)
			s.tx_end_seen = true;
			s.drop_wait = true;
			tx_terminate(now, tx_inflight());
			break;
		}
		if (s.cfg.rmo && s.started == 0)
			stall_ms += DMR_CALL_TX_ALIGN_GRACE_MS;
		if (elapsed(now, s.tx_progress_ms, true, stall_ms)) {
			// Through a repeater, a start that never got a slot (no timing at all, so the modem's own wait never ran
			// out): wake the repeater again, as for a start the modem gave up (tx_rewake)
			if (s.cfg.rmo && s.started == 0 && !s.rewoken && s.ptt) {
				s.modem->tx_abort();
				if (tx_rewake(now))
					break;
			}
			tx_deny(DMR_TX_ERR_STALLED);
			break;
		}
#if CONFIG_SPDR
		// S6: the release lasted: the over ends at the next superframe boundary, as any other
		if (s.tx_hold && !s.stop_req && (uint32_t)(now - s.tx_hold_ms) >= DMR_CALL_SCHEME_HOLD_MS) {
			s.tx_hold = false;
			tx_stop();
			s.view.tx_released = true;
			s.dirty = true;
		}
#endif
		if (s.cfg.tot_s && !s.stop_req && (uint32_t)(now - s.tx_start_ms) >= (uint32_t)s.cfg.tot_s * 1000u) {
			tx_stop();
			s.tot_hit = true;
		}
		tx_fill(now);
		break;
	}
	case TX_END:
		if (!before(now, s.deadline)) {
			s.modem->tx_abort();	// tx_done overdue
			if (!tx_rewake(now))
				tx_finished(now);
		}
		break;
	case TX_DATA:
		if (!before(now, s.deadline))
			tx_deny(DMR_TX_ERR_TIMEOUT);
		else
			tx_data_fill(now);
		break;
	case TX_DATA_END:
		if (!before(now, s.deadline))
			data_end(DMR_TX_OK);	// tx_done overdue: the bursts went (data_end aborts the modem)
		break;
	default:
		break;
	}
}

// --- Events (consumer) ---

// The reverse channel (ETSI TS 102 361-2 6.3; TS 102 361-4 6.4.14, 6.4.15.2): while our voice goes out, a cease command
// or cease request ends the over after burst F with a terminator (tx_fill's stop_req), and PTT must be released before
// the next. A dedicated RC burst (BPTC, CRC-7 and color code checked) is obeyed the first time: the sender may send it
// only once (-2 6.3.5). One embedded in a voice burst F is checked by its 7-bit CRC alone, which an ordinary burst F's
// null fragment passes once in 128, so it needs a second within DMR_CALL_RC_CONFIRM_MS; the site repeats it every
// 360 ms. A cease request is handled like a cease command, under the same rule. Power commands are only counted:
// the radio keeps the power it was set to
static void rc_heard(uint32_t arg, uint32_t now)
{
	int c = dmrFecRcInfoDecode((uint16_t)(arg & 0x7FFu));

	if (c < 0) {
		stats.rc_bad++;
		return;
	}
	stats.rc_good++;
	stats.rc_last = (uint8_t)c;
	if ((c != DMR_RC_CEASE && c != DMR_RC_CEASE_REQUEST) || s.tx != TX_ON || s.stop_req)
		return;
	bool embedded = ((arg >> 16) & DMR_RC_EMBEDDED) != 0;

	if (!embedded || (s.rc_cease_ms != 0 && (uint32_t)(now - s.rc_cease_ms) <= DMR_CALL_RC_CONFIRM_MS)) {
		s.stop_req = true;
		s.view.tx_air = false;
		s.ceased = true;
		stats.rc_ceased++;
		s.dirty = true;
	}
	s.rc_cease_ms = now | 1u;
}

static void handle_event(const evq_item_t *it, uint32_t now)
{
	switch (it->kind) {
	case DMR_EV_BURST_RX:
		if (it->has_burst) {
#if DMR_RX_TRACE
			tr_begin();
#endif
			rx_burst(&it->burst, now, it->arg);
#if DMR_RX_TRACE
			tr_add(tr_burst(&it->burst), it->ts, it->arg, now);
#endif
		}
		break;
	case DMR_EV_VOICE_LOST:
#if DMR_RX_TRACE
		tr_begin();
#endif
		if (s.rx == RXC_PLAY && !transmitting() && (it->ts == 0 || s.call_ts == 0 || it->ts == s.call_ts)) {
			// The next burst is concealed now; if it still comes, the repeat rule drops it (same index)
			sink_lost(DMR_AMBE_FRAMES_PER_BURST);
			if (s.have_index)
				s.next_index = (uint8_t)((s.next_index + 1) % 6);
		}
#if DMR_RX_TRACE
		tr_add('L', it->ts, it->arg, now);
#endif
		break;
	case DMR_EV_TX_SLOT_STARTED:
		if (transmitting()) {
			s.started++;
			s.tx_progress_ms = now;
			if (s.tx == TX_ON && s.started == 1) {
				s.tx_heard_ms = now;	// the drop check's reference until the repeater is heard
				s.view.tx_air_ms = now;
#if CONFIG_S6_TONES
				if ((int32_t)(now - it->at) > 0)	// (never after now)
					s.view.tx_air_ms = it->at;
#endif
				s.view.tx_air = !s.stop_req;
			}
		}
		break;
	case DMR_EV_RC:
		rc_heard(it->arg, now);
		break;
	case DMR_EV_TX_REJECTED:
		if (tx_rewake(now))
			break;
		if (transmitting())
			tx_deny(DMR_TX_ERR_REJECTED);
		break;
	case DMR_EV_TX_DONE:
		if (tx_rewake(now)) {
			break;
		} else if (s.tx == TX_END) {
			tx_finished(now);
		} else if (s.tx == TX_DATA_END) {
			data_end(DMR_TX_OK);
		} else if (s.tx == TX_WAKE && s.started != 0) {
			// Only once our CSBK went: a refused voice start's DMR_EV_TX_DONE follows its DMR_EV_TX_REJECTED, after
			// tx_rewake already sent us here
			wake_listen(true);
			s.tx = TX_WAKE_LISTEN;
			s.deadline = now + DMR_CALL_WAKEUP_LISTEN_MS;
		} else if (s.tx == TX_WAKE && !s.modem->is_transmitting()) {
			// Our CSBK's transmission ended without its slot (not a stale DMR_EV_TX_DONE: ours would still be
			// sending): it never went on air. The next try at once, not after DMR_CALL_TX_DONE_GUARD_MS
			stats.tx_wake_lost++;
			s.tx = TX_WAKE_LISTEN;
			s.deadline = now;
		}
		break;
	case DMR_EV_SYNC_LOST:
		if (!transmitting()) {
			bool cut = s.rx != RXC_NONE;
			bool at_start = cut && !s.rx_voice_heard;
			if (cut)
				stats.rx_end_sync++;
			rx_end(now);
			if (at_start) {
				// Lost before any voice: a receiver restart at the call's start, its headers may come back. A
				// call lost later (its terminator missed) and the same talker's next over are two calls. A second
				// loss with no call open keeps the first one's (rx_end clears it)
				s.rx_sync_cut = true;
			}
		}
		break;
	default:
		break;
	}
}

// --- API ---

void dmr_call_config_default(dmr_call_config_t *cfg)
{
	memset(cfg, 0, sizeof(*cfg));
	cfg->cc = 1;
	cfg->ts = 1;
	cfg->talk_target.id = 9;
	cfg->access = DMR_ACCESS_POLITE_CC;
	cfg->reply_window_s = DMR_CALL_REPLY_WINDOW_S;
	cfg->wakeup_attempts = DMR_CALL_WAKEUP_ATTEMPTS;
	cfg->fade_ms = DMR_CALL_FADE_MS;
	cfg->cc2 = -1;
}

void dmr_call_init(const hal_dmr_modem_t *modem)
{
	memset(&s, 0, sizeof(s));
	evq_reset();
	evq_drops = 0;
	memset(&stats, 0, sizeof(stats));
	evq_drops_base = tx_underruns_base = 0;
	tick_count = 0;
	s.modem = modem;
	dmr_call_config_default(&s.cfg);
	s.view.cc = s.cfg.cc;
	s.view.ts = s.cfg.ts;
}

void dmr_call_set_voice(const dmr_voice_sink_t *sink, const dmr_voice_source_t *source)
{
	// Another voice path (an SPDR channel's or a DMR channel's) while a call runs: the call ends now, on the path that
	// has its sound. dmr_call_configure would end it on the new one, and the old one would play and keep its sound on
	if (sink != s.sink && s.rx == RXC_PLAY)
		rx_end(s.now);
	if (source != s.source && s.tx == TX_ON)
		source_end();
	s.sink = sink;
	s.source = source;
}

// Through a repeater the modem keeps to our slot, unless the monitor hears both or a trunked control channel is
// received on both
static int8_t lock_slot(void)
{
#if CONFIG_SPDR
	if (s.cfg.scheme != NULL)
		return 0;	// a call at 3200 is in both, whatever the channel's rate
#endif
	return s.cfg.rmo && !s.cfg.listen.both_ts && !s.cfg.both_slots ? (int8_t)s.cfg.ts : 0;
}

static void modem_config(dmr_config_t *mc)
{
	mc->own_id = s.cfg.own_id;
	mc->cc = (int8_t)s.cfg.cc;
	mc->access = s.cfg.access;
	mc->repeater = s.cfg.rmo;
}

static int8_t modem_cc_filter(void)
{
	bool two_cc = sfr_user() && s.cfg.cc2 >= 0 && s.cfg.cc2 != s.cfg.cc;	// an ERDM user: the stack filters

	return (s.cfg.listen.any_cc || s.cfg.access == DMR_ACCESS_POLITE_ALL || two_cc) ? -1 : (int8_t)s.cfg.cc;
}

static void modem_apply(void)
{
	dmr_config_t mc;

	modem_config(&mc);
	// A slot change on the same channel (a trunked call on the control channel's carrier, the other slot of a
	// repeater) keeps the modem's sync: a restart would search again and miss the call's start
	if (!s.mc_ok || mc.own_id != s.mc.own_id || mc.cc != s.mc.cc || mc.access != s.mc.access ||
	    mc.repeater != s.mc.repeater) {
		s.modem->configure(&mc);
		s.mc = mc;
		s.mc_ok = true;
	}
	s.modem->set_cc_filter(modem_cc_filter());
	s.modem->rx_lock_slot(lock_slot());
}

void dmr_call_configure(const dmr_call_config_t *cfg)
{
	bool rf_change = !s.configured || cfg->cc != s.cfg.cc || cfg->ts != s.cfg.ts || cfg->rmo != s.cfg.rmo ||
			 cfg->access != s.cfg.access || cfg->crypt_ctx != s.cfg.crypt_ctx ||
			 cfg->tx_crypt_alg != s.cfg.tx_crypt_alg || cfg->tx_crypt_key_id != s.cfg.tx_crypt_key_id ||
			 cfg->own_id != s.cfg.own_id || cfg->sfr_user != s.cfg.sfr_user || cfg->tx_sync != s.cfg.tx_sync ||
			 cfg->rx_sync != s.cfg.rx_sync || cfg->sfr_rx != s.cfg.sfr_rx || cfg->cc2 != s.cfg.cc2 ||
			 cfg->both_slots != s.cfg.both_slots;
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
	// To or from a channel with a key that is not loaded (no hook to tell it by): the call ends with its channel
	rf_change = rf_change || cfg->rx_crypt_required != s.cfg.rx_crypt_required;
#endif
#if CONFIG_SPDR
	rf_change = rf_change || cfg->scheme != s.cfg.scheme || cfg->scheme_ctx != s.cfg.scheme_ctx;
#endif
	// Digital monitor on or off widens or narrows what the modem passes, on the same channel: the call being heard
	// and the reply window stay (a call heard as not ours plays at once, rx_recheck)
	bool filter_change = cfg->listen.any_cc != s.cfg.listen.any_cc || cfg->listen.both_ts != s.cfg.listen.both_ts;
	bool target_change = !same_target(cfg->talk_target, s.cfg.talk_target);

	if (rf_change && s.configured) {
		if (s.data_active && s.modem)
			data_end(DMR_TX_ERR_REJECTED);
		if (transmitting() && s.modem)
			s.modem->tx_abort();
		if (s.tx == TX_ON)
			source_end();
		if (s.tx != TX_NONE)
			s.tx = s.ptt ? TX_DENIED : TX_NONE;
#if CONFIG_SPDR
		scheme_forget();	// (the scheme before the change)
#endif
		rx_end(s.now);
		s.rpt_seen = s.rpt_bursts = false;
	}
	if (rf_change || filter_change)
		s.hold_ts = 0;	// another channel, or the slot filter or Monitor changed: no slot is held
	s.cfg = *cfg;
	if (s.cfg.ts != 2)
		s.cfg.ts = 1;
	s.cfg.cc &= 0x0F;
	if (s.cfg.reply_window_s > 30)
		s.cfg.reply_window_s = 30;
	if (s.cfg.reply_window_private_s > 30)
		s.cfg.reply_window_private_s = 30;
	s.cfg.tx_alias[DMR_TA_TEXT_MAX] = '\0';
	if (rf_change || target_change)
		s.reply_set = false;	// temporary state ends with the channel (docs/ux 1)
	s.configured = true;
	s.view.cc = s.cfg.cc;
	s.view.ts = s.cfg.ts;
	s.view.rmo = s.cfg.rmo;
	s.dirty = true;
	// Digital monitor off with a call heard on the other slot or in another color code: only the channel's slot and
	// code are heard now (the modem's slot lock and code filter, the burst filter here), so that call ends, and one
	// still on the channel's slot and code is reported again. Only a known slot (rx_ts): a direct mode label can be a
	// guess, and nothing drops such a call after the change, so ending it would only cut it and join it again
	bool slot_left = !s.cfg.listen.both_ts && s.view.rx_ts != 0 && s.view.rx_ts != s.cfg.ts && !sfr_user();
	bool cc_left = !s.cfg.listen.any_cc && s.rx_cc_known && s.view.rx_cc != s.cfg.cc &&
		       !(sfr_user() && s.cfg.cc2 >= 0 && s.view.rx_cc == s.cfg.cc2);
	bool narrowed = filter_change && !rf_change && s.rx != RXC_NONE && (slot_left || cc_left);
	if (narrowed)
		rx_end(s.now);
	if (s.running && (rf_change || filter_change))
		modem_apply();
	// The call ended above may still be on the air: the modem reports it again, with its LC (issue 1759)
	if (s.running && (rf_change || narrowed) && s.modem->rx_call_ended)
		s.modem->rx_call_ended();
#if CONFIG_SPDR
	if (s.cfg.scheme != NULL) {
		scheme_rx(rf_change ? DMR_SCHEME_EV_STOP : DMR_SCHEME_EV_RETRY, NULL, 0, s.now);
		return;
	}
#endif
	if (!rf_change && s.rx == RXC_OTHER)
		rx_recheck(s.now);
}

bool dmr_call_start(void)
{
	dmr_config_t mc;

	if (!s.modem)
		return false;
	if (s.running)
		return true;
	evq_reset();
	modem_config(&mc);
	if (!s.modem->start(&mc, on_event, NULL))
		return false;
	s.running = true;
	s.mc = mc;
	s.mc_ok = true;
	s.modem->set_cc_filter(modem_cc_filter());
	s.modem->rx_lock_slot(lock_slot());
	s.dirty = true;
	return true;
}

void dmr_call_stop(void)
{
	if (!s.running)
		return;
	if (s.data_active)
		data_end(DMR_TX_ERR_REJECTED);
	if (transmitting())
		s.modem->tx_abort();
	if (s.tx == TX_ON)
		source_end();
	s.tx = TX_NONE;
#if CONFIG_SPDR
	scheme_forget();
#endif
	s.wake_listening = false;
	rx_end(s.now);
	s.modem->stop();
	s.running = false;
	evq_reset();
	s.dirty = true;
}

void dmr_call_ts_release(void)
{
	s.hold_ts = 0;
}

void dmr_call_ptt(bool down)
{
	s.ptt = down;
}

void dmr_call_set_tx_gps(const dmr_gps_t *gps)
{
	s.tx_gps_set = gps != NULL;
	if (gps)
		s.tx_gps = *gps;
}

// The view changes only when a window was running: a scan calls this on every step
void dmr_call_reply_cancel(void)
{
	if (s.reply_set) {
		s.reply_set = false;
		s.dirty = true;
	}
}

// Data or CSBK bursts heard lately on our slot: RX in the view, though no call is running (they don't set s.rx)
static bool data_receiving(uint32_t now)
{
	return !elapsed(now, s.last_data_ms, s.data_seen, fade_ms());
}

#if (CONFIG_S6_CODEPLUG && CONFIG_DMR_AES) || CONFIG_SPDR
// S6: a call whose key is not known yet: one that waited its time (DMR_CALL_KEY_WAIT_MS) counts as muted. It still plays when its
// key is found later
static uint8_t key_wait(uint32_t now)
{
	uint32_t most = DMR_CALL_KEY_WAIT_MS;

#if CONFIG_SPDR
	if (s.cfg.scheme != NULL)
		most = DMR_CALL_SPDR_KEY_WAIT_MS;
#endif
	return elapsed(now, s.key_wait_ms, true, most) ? DMR_CALL_MUTED : DMR_CALL_KEY_WAIT;
}
#endif

// S6: whether the call that plays gives sound, or none because of its key (dmr_call_mute_t)
static uint8_t rx_mute(uint32_t now)
{
#if CONFIG_S6_CODEPLUG
	bool enc = (s.view.caller.svc & DMR_SVC_PRIVACY) != 0 || s.view.caller.pi_header;

#if CONFIG_SPDR
	if (s.cfg.scheme != NULL)
		return DMR_CALL_HEARD;		// SPDR plays only what its key opened
#endif
	if (rx_clear_muted())
		return DMR_CALL_MUTED;
	if (!enc || s.rx_opens)
		return DMR_CALL_HEARD;
#if CONFIG_DMR_AES
	if (s.cfg.crypt != NULL)
		return s.rx_shut ? DMR_CALL_MUTED : key_wait(now);
#endif
	return s.cfg.privacy != NULL && !s.view.caller.pi_header ? DMR_CALL_HEARD : DMR_CALL_MUTED;
#else
	(void)now;
	return DMR_CALL_HEARD;
#endif
}

static void view_update(uint32_t now)
{
	dmr_call_view_t *v = &s.view;
	uint8_t state, phase;

	if (transmitting() || s.tx == TX_WAKE_LISTEN || s.tx == TX_PERMIT)
		state = DMR_CALL_STATE_TX;
	else
		state = s.rx != RXC_NONE || data_receiving(now) ? DMR_CALL_STATE_RX : DMR_CALL_STATE_IDLE;

	switch (s.tx) {
	case TX_ACCESS:		// a burst list waiting for the slot is the list's, as during its wake-up
		phase = s.data_active ? DMR_CALL_PHASE_TX_DATA : DMR_CALL_PHASE_TX_ACCESS;
		break;
	case TX_PERMIT:		// still receiving: not on air yet
		phase = DMR_CALL_PHASE_TX_PERMIT;
		break;
	case TX_WAKE:
	case TX_WAKE_LISTEN:
		phase = s.data_active ? DMR_CALL_PHASE_TX_DATA : DMR_CALL_PHASE_TX_WAKEUP;
		break;
	case TX_ON:
		phase = DMR_CALL_PHASE_TX_VOICE;
		break;
	case TX_END:
		phase = DMR_CALL_PHASE_TX_ENDING;
		break;
	case TX_DENIED:
		phase = DMR_CALL_PHASE_TX_DENIED;
		break;
	case TX_DATA:
	case TX_DATA_END:
		phase = DMR_CALL_PHASE_TX_DATA;
		break;
	default:
		phase = s.rx == RXC_PLAY ? DMR_CALL_PHASE_RX_VOICE
					 : (s.rx == RXC_OTHER ? DMR_CALL_PHASE_RX_BUSY : DMR_CALL_PHASE_IDLE);
		break;
	}

	uint8_t mute = phase == DMR_CALL_PHASE_RX_VOICE ? rx_mute(now) : DMR_CALL_HEARD;
#if CONFIG_SPDR
	// On an SPDR channel a call that does not play may be one whose key check is still to come; with no key none is
	if (phase == DMR_CALL_PHASE_RX_BUSY && s.cfg.scheme != NULL)
		mute = s.cfg.scheme_no_key ? DMR_CALL_MUTED : key_wait(now);
#endif
	bool reply = reply_running(now);
	uint8_t reply_s = reply ? (uint8_t)((s.reply_until - now + 999u) / 1000u) : 0;
	dmr_target_t target = effective_target(now);
	bool rpt = s.cfg.rmo && repeater_up(now);
	uint32_t call_ms = 0;

	if ((state != DMR_CALL_STATE_IDLE) && (s.rx != RXC_NONE || s.tx == TX_ON || s.tx == TX_END))
		call_ms = now - v->call_start_ms;

	if (state != v->state || phase != v->phase || reply != v->reply_active || reply_s != v->reply_s ||
	    !same_target(target, v->tx_target) || rpt != v->repeater_up || call_ms / 1000u != v->call_ms / 1000u ||
	    evq_drops != v->evq_overflows || mute != v->mute)
		s.dirty = true;
	v->state = state;
	v->phase = phase;
	v->mute = mute;
	v->reply_active = reply;
	v->reply_s = reply_s;
	v->tx_target = target;
	v->repeater_up = rpt;
	v->call_ms = call_ms;
	v->evq_overflows = evq_drops;
#if CONFIG_SPDR
	v->tx_hold = s.tx == TX_ON && s.tx_hold;
	{
		spdr_card_view_t card;

		if (s.cfg.scheme == NULL && (s.card.live || s.card.after || s.card.wait.have))
			spdr_card_forget(&s.card);	// the SPDR channel is left: nothing of its caller stays
		spdr_card_get(&s.card, now, &card);
		if (memcmp(&card, &v->card, sizeof(card)) != 0) {
			v->card = card;
			s.dirty = true;
		}
		if (v->card_lone.n != s.card.lone.n) {
			v->card_lone = s.card.lone;
			s.dirty = true;
		}
		v->card_calls = s.card.calls;
	}
#endif
	if (s.dirty) {
		v->serial++;
		s.dirty = false;
	}
}

void dmr_call_poll(uint32_t now_ms)
{
	s.now = now_ms;
	if (s.running) {
		uint8_t head = __atomic_load_n(&evq_head, __ATOMIC_ACQUIRE);

		while (evq_tail != head) {
			handle_event(&evq[evq_tail & (DMR_CALL_EVQ_DEPTH - 1)], now_ms);
			__atomic_store_n(&evq_tail, (uint8_t)(evq_tail + 1), __ATOMIC_RELEASE);
		}

		uint32_t tc = __atomic_load_n(&tick_count, __ATOMIC_ACQUIRE);

		if (tc != s.tick_seen) {
			s.tick_seen = tc;
			// Slot number toggling: a repeater's CACH. Not while a transmission waits for its first slot: the
			// modem's slot numbers then come from the timing it last had, and kept a repeater that had dropped
			// "up", so the start was never woken (issue 524)
			// Nor where the modem gives the repeater's bursts (receiving, or listening between ours): they say it is
			// up, its slot numbers don't. The modem keeps those running on the timing it last had, and a repeater
			// that had dropped counted as up for a key-up 0.6 s later, or as answering a wake-up (issue 538)
			// And never on their own: they only hold a repeater its bursts already showed up (through our over, when
			// nothing between our bursts is heard). The HR_C6000 labels slots from its CACH TC reads, which noise
			// gives too: on a duplex channel with nothing on its output, a repeater no burst had ever shown came up
			// from them 7 to 19 s after the channel was selected, and a key-up then skipped its wake-up (issue 721)
			// A modem whose ticks are CACHs heard (cach_ticks) reports no idle bursts: there they are the repeater's
			// only sign, and noise doesn't give them
			if (s.cfg.rmo && tick_alt > 3 && (MODEM_CACH_TICKS || repeater_up(now_ms)) && !tx_waiting() &&
			    !(s.rpt_bursts && !MODEM_CACH_TICKS && (!transmitting() || s.tx_listening))) {
				s.rpt_last_ms = now_ms;
				s.rpt_seen = true;
			}
		}
	}

#if DMR_RX_TRACE
	if (tr.n && elapsed(now_ms, tr.last_ms, true, TRACE_IDLE_MS))
		tr_flush();
#endif

#if CONFIG_SFR && CONFIG_SFR_DUALPATH_RX
	if (s.vq_n)
		dual_drain(now_ms);
#endif
	// Fade: no burst on the call for a while ends it. The call may still be on the air past a gap (a receiver restart
	// on a filter change, digital monitor on or off): the modem reports it again, with its LC
#if CONFIG_SPDR
	if (s.cfg.scheme != NULL)
		scheme_rx(DMR_SCHEME_EV_POLL, NULL, 0, now_ms);
	else
#endif
	if (s.rx != RXC_NONE && elapsed(now_ms, s.last_rx_ms, true, fade_ms())) {
		stats.rx_end_fade++;
		rx_end(now_ms);
		if (s.running && s.modem->rx_call_ended)
			s.modem->rx_call_ended();
	}
	if (s.le_active && elapsed(now_ms, s.le_last_ms, true, fade_ms()))
		le_reset();

	if (s.ptt != s.ptt_seen) {
		s.ptt_seen = s.ptt;
		if (s.ptt)
			tx_ptt_pressed(now_ms);
		else
			tx_ptt_released();
	}
	if (s.running)
		tx_poll(now_ms);
#if CONFIG_SPDR
	scheme_forget();
#endif
	view_update(now_ms);
}

const dmr_call_view_t *dmr_call_view(void)
{
	return &s.view;
}

bool dmr_call_channel_clear(uint32_t now_ms)
{
	if (transmitting() || s.rx != RXC_NONE)
		return false;
	if (!s.cfg.rmo)
		return elapsed(now_ms, s.last_activity_ms, s.activity_seen, DMR_CALL_LBT_DMO_MS);
	return elapsed(now_ms, s.last_activity_ms, s.activity_seen, DMR_CALL_LBT_RMO_MS) &&
	       elapsed(now_ms, s.last_call_end_ms, s.call_end_seen, DMR_CALL_RMO_HANG_MS);
}

void dmr_call_scheme_lead(uint8_t headers)
{
#if CONFIG_SPDR
	s.scheme_lead = headers;
#else
	(void)headers;
#endif
}

bool dmr_call_burst_since(uint32_t ms)
{
	return s.any_seen && (int32_t)(s.last_any_ms - ms) >= 0;
}

bool dmr_call_last_activity(uint32_t *ms)
{
	*ms = s.last_activity_ms;
	return s.activity_seen;
}

void dmr_call_tx_alias(char out[DMR_TA_TEXT_MAX + 1])
{
	memcpy(out, s.cfg.tx_alias, DMR_TA_TEXT_MAX + 1);
	out[DMR_TA_TEXT_MAX] = '\0';
}

void dmr_call_get_stats(dmr_call_stats_t *out)
{
	*out = stats;
	out->tx_underruns = s.view.tx_underruns - tx_underruns_base;
	out->evq_overflows = evq_drops - evq_drops_base;
}

void dmr_call_reset_stats(void)
{
	memset(&stats, 0, sizeof(stats));
	tx_underruns_base = s.view.tx_underruns;
	evq_drops_base = evq_drops;
}

void dmr_call_set_wake_listen(void (*fn)(bool listen))
{
	wake_listen_fn = fn;
}

// Told before the board keys: its tx() then only arms, and the first burst's wake_listen(false) keys
void dmr_call_key_listening(void)
{
	if (s.cfg.rmo && RFOUNDRY_PACKET_MODEM && wake_listen_fn != NULL) {
		s.wake_listening = true;
		wake_listen_fn(true);
	}
}

void dmr_call_key_refused(void)
{
	wake_listen(false);
}

void dmr_call_set_wake(void (*fn)(void))
{
	wake_fn = fn;
}

void dmr_call_set_data_rx(dmr_data_rx_fn fn, void *ctx)
{
	s.data_rx = fn;
	s.data_rx_ctx = ctx;
}

bool dmr_call_data_tx(const dmr_data_source_t *src)
{
	if (!s.modem || !s.running || !s.configured || s.tx != TX_NONE || s.ptt || s.data_active || src == NULL ||
	    src->next == NULL || modem_fault())
		return false;
#if CONFIG_SPDR
	if (s.cfg.scheme != NULL)
		return false;	// S6: no data, signaling or registration on a scheme's channel, whoever asks
#endif
	s.data = *src;
	s.data_active = true;
	s.data_staged = false;
	s.tx_since = s.now;
	s.wake_tries = 0;
	s.view.tx_released = false;	// a new transmission: a wake-up isn't the last call's tail
	s.dirty = true;
	TR_TX(src->tag, false, src->count, 0);
	if (s.cfg.rmo && !repeater_up(s.now)) {
		tx_wakeup(s.now);
	} else if (s.cfg.rmo) {
		s.slot_waiting = false;
		s.tx = TX_ACCESS;	// through the repeater only once the modem has settled the slot numbering (slot_unverified)
		tx_access(s.now);
	} else {
		tx_start_data(s.now);
	}
	return true;
}

bool dmr_call_data_busy(void)
{
	return s.data_active;
}

void dmr_call_set_rx_tap(dmr_rx_tap_fn fn, void *ctx)
{
	s.rx_tap = fn;
	s.rx_tap_ctx = ctx;
}

uint32_t dmr_call_ticks(int8_t *ts)
{
	if (ts)
		*ts = tick_ts;
	return __atomic_load_n(&tick_count, __ATOMIC_ACQUIRE);
}

uint32_t dmr_call_short_lc(uint32_t *slc, uint32_t *bad)
{
	uint32_t n = __atomic_load_n(&slc_good, __ATOMIC_ACQUIRE);
	*slc = __atomic_load_n(&slc_last, __ATOMIC_RELAXED);
	*bad = __atomic_load_n(&slc_bad, __ATOMIC_RELAXED);
	return n;
}

uint8_t dmr_call_tick_at(uint32_t n, int8_t *ts)
{
	uint32_t now = __atomic_load_n(&tick_count, __ATOMIC_ACQUIRE);
	if (n == 0 || n > now || now - n >= TICK_RING - 1u) {
		*ts = 0;	// not counted yet, or written over (one entry kept spare for the producer)
		return 0;
	}
	uint8_t v = tick_ring[n % TICK_RING];
	*ts = (int8_t)(v & 3u);
	return (uint8_t)(v >> 2);
}
