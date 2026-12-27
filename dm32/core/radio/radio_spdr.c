// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: an SPDR channel in the radio (radio_spdr.h)
#include "config.h"
#if CONFIG_SPDR
#include <string.h>
#include "board.h"
#include "hal_time.h"
#include "codeplug/s6_keystore.h"
#include "dmr/dmrAes.h"
#include "radio/radio.h"
#include "radio/radio_spdr.h"
#if CONFIG_GPS
#include "position/position.h"
#endif
#include "spdr/spdr_call.h"
#include "spdr/spdr_counter.h"
#include "spdr/spdr_start.h"
#include "spdr/spdr_voice.h"
#include "storage/storage.h"

RFOUNDRY_KEY_RAM static spdr_call_t call;
RFOUNDRY_KEY_RAM static spdr_rng_t rng;
RFOUNDRY_KEY_RAM static spdr_start_t start;
static bool started;
static uint8_t loaded;		// the key the call holds, 1-12; 0 = none
static uint32_t loaded_serial;	// the key store's serial when it was taken

/*
 * The call counter's two copies in the data flash (spdr/spdr_counter.h; DM-32: 0xF20000 and 0xF21000). The counter
 * alone carries the promise that no start number comes twice, so it is in no settings record and no codeplug: a
 * settings reset, an erased settings ring, a factory reset, another build's settings record, a CPS Write or Restore
 * do not reach it, and the CPS link refuses to read or write it (cps_openfw.c).
 *
 * WIPE RADIO (for that package): these two units must NOT be erased. A wipe erases the keys, and under new keys a
 * start number that comes again harms nothing; but the CPS can load the same key again after the wipe, and then
 * every number the radio used before the wipe would come again under it. So the counter survives a Wipe Radio.
 */
_Static_assert(SPDR_COUNTER_MAX == SPDR_START_LAST, "one end for the counter and its store");
static spdr_counter_t counter;		// the start-up task (radio_spdr_boot), then the housekeeping task alone
static bool booted, fresh;		// radio_spdr_boot ran; and the radio core has not taken its result yet
static bool counter_ok;			// the flash holds a counter: false = "SPDR Error", never a start from 0
static uint32_t flash_end;		// the value the flash holds for sure (the radio task's copy)
static uint32_t boot_before;		// the value radio_spdr_boot found
static bool boot_ok;			// ... and its save of the next one is in the flash
// A save between overs: the radio task asks, the housekeeping task writes the flash (an erase takes up to 0.4 s)
static volatile uint32_t save_want;	// the value to save, 0 = none
static volatile uint8_t save_done;	// 0 not yet, 1 in the flash and read back, 2 failed

// NOT a random source, and nothing leans on it (protocol 7.4.1: "not counted on"): the time since power-on and the
// number of draws. It can repeat from one power-on to the next. That no start number comes twice is the saved call
// counter's work alone; this only fills the mix's third input
static void noise(uint8_t n[SPDR_START_NOISE], void *ctx)
{
	static uint32_t draws;
	uint32_t ms = hal_millis();

	(void)ctx;
	draws++;
	memcpy(&n[0], &ms, sizeof(ms));
	memcpy(&n[4], &draws, sizeof(draws));
}

static bool c0_fn(uint64_t *c0, void *ctx)
{
	return spdr_start_c0((spdr_start_t *)ctx, c0);
}

void radio_spdr_boot(void)
{
	const hal_flash_map_t *m = storage_map();

	storage_lock();
	counter_ok = m != NULL && spdr_counter_load(&counter, board.flash, m->s6_count_addr);
	boot_before = counter_ok ? counter.value : 0;
	// Usable only once it is in the flash and read back: a power cut before that leaves the old value, and the
	// next start begins at the same block with nothing sent from it
	boot_ok = counter_ok && boot_before < SPDR_START_LAST && spdr_counter_save(&counter, boot_before + 1u);
	storage_unlock();
	flash_end = boot_ok ? boot_before + 1u : boot_before;
	save_want = 0;
	save_done = 0;
	booted = fresh = true;
}

void radio_spdr_start(void)
{
	uint8_t id[HAL_HARDWARE_ID_LEN];
	bool have = board.system != NULL && board.system->hardware_id != NULL && board.system->hardware_id(id);

	if (!booted)
		radio_spdr_boot();
	// Once per power-on: a second start of the radio core goes on with the numbers it has
	if (fresh || !started) {
		// No counter in the flash is as no serial number: no start number, ever
		spdr_start_init(&start, have && counter_ok ? id : NULL, flash_end);
		start.noise = noise;
		if (boot_ok)
			spdr_start_boot(&start, boot_before);
		boot_ok = false;
		fresh = false;
		spdr_rng_init_c0(&rng, c0_fn, &start);
	}
	if (!started)
		spdr_call_init(&call, &rng);
	started = true;
	loaded = 0;
	spdr_call_wipe(&call);
}

uint8_t radio_spdr_tx_deny(const channel_t *ch)
{
	if (!started || ch->s6_key == 0 || ch->s6_key != loaded)
		return TXDENY_AES_KEY;		// "No Key"
	return spdr_start_ready(&start) ? TXDENY_NONE : TXDENY_SPDR;	// "SPDR Error"
}

void radio_spdr_leave(void)
{
	if (started && loaded != 0)
		spdr_call_wipe(&call);
	loaded = 0;
}

void radio_spdr_configure(const channel_t *ch, dmr_call_config_t *cfg)
{
	uint8_t key[S6_KEYSTORE_VALUE];

	if (!started)
		radio_spdr_start();
	// The over is the scheme's or there is none; what a DMR channel may add to its overs is taken away here too
	cfg->tx_crypt_required = true;
	cfg->scheme = &spdr_call_ops;
	cfg->scheme_ctx = &call;
	cfg->privacy = NULL;
	cfg->crypt = NULL;
	cfg->crypt_mi = NULL;
	cfg->tx_crypt_alg = 0;
	cfg->tx_alias[0] = '\0';
	if (cfg->tot_s == 0 || cfg->tot_s > RADIO_SPDR_TOT_MAX_S)
		cfg->tot_s = RADIO_SPDR_TOT_MAX_S;
	// The rate of our next over, its flags and its voice. Receiving takes each call's own
	spdr_call_set_rate(&call, spdr_rate_or_standard(ch->s6_rate));
	// The same key again (a reload that changed something else): the call that plays goes on
	if (loaded != 0 && loaded == ch->s6_key && loaded_serial == s6_keystore_serial())
		return;
	loaded = 0;
	loaded_serial = s6_keystore_serial();
	if (ch->s6_key >= 1 && ch->s6_key <= S6_KEYSTORE_KEYS && s6_keystore_get(ch->s6_key, key)) {
		spdr_call_set_channel(&call, key);
		loaded = ch->s6_key;
	} else {
		spdr_call_set_channel(&call, NULL);	// "No Key": nothing is sent and nothing opens
	}
	dmrAesWipe(key, sizeof(key));
	cfg->scheme_no_key = loaded == 0;
}

#if CONFIG_GPS
// The radio's own fix for the position packet: the board GPS only (never a typed or a host's position), every new one
// with its time. The GPS off: none, and the last one is forgotten
static void own_fix(uint32_t now_ms)
{
	static uint32_t looked, fed;
	static bool any;
	position_fix_t f;
	position_gps_t g;
	bool on = position_gps_enabled();

	spdr_call_gps(&call, on);
	if (!on) {
		any = false;
		return;
	}
	if ((uint32_t)(now_ms - looked) < 500u)
		return;
	looked = now_ms;
	if (position_fix(&f, now_ms) != POSITION_SRC_GPS || (any && f.ms == fed))
		return;
	if (!position_gps(&g, now_ms) || !g.fix)
		return;
	any = true;
	fed = f.ms;
	spdr_call_own_fix(&call, f.ms, g.lat, g.lon, g.hdop10 != 0xFFFFu, (uint16_t)(g.hdop10 != 0xFFFFu ? (g.hdop10 > 6553u ? 65535u : g.hdop10 * 10u) : 0u));
}
#endif

void radio_spdr_poll(uint32_t now_ms)
{
	if (!started)
		return;
#if CONFIG_GPS
	own_fix(now_ms);
#endif
	if (save_done != 0) {
		uint32_t v = save_want;
		bool ok = save_done == 1;

		save_want = 0;
		save_done = 0;
		if (ok)
			flash_end = v;
		if (start.pending == v) {
			if (ok)
				spdr_start_saved(&start, v);
			else
				spdr_start_drop(&start);	// asked again at the next poll
		}
		return;
	}
	if (save_want != 0)
		return;		// the housekeeping task has it
	uint32_t r = spdr_start_reserve(&start);

	if (r != 0)
		save_want = r;
}

void radio_spdr_housekeeping(void)
{
	uint32_t v = save_want;

	if (v == 0 || save_done != 0)
		return;
	storage_lock();
	bool ok = spdr_counter_save(&counter, v);
	storage_unlock();
	save_done = ok ? 1 : 2;
}
#endif
