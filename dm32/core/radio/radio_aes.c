// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors (MIT)
// Copyright (c) 2026 Sentinel6 Systems (changes, GPL-3.0-or-later)
#include "config.h"
#if CONFIG_DMR_AES
#include <string.h>
#include "board.h"
#include "codeplug/codeplug_records.h"
#if CONFIG_S6_CODEPLUG
#include "codeplug/s6_keystore.h"
#include "spdr/spdr_counter.h"
#include "storage/storage.h"
#endif
#include "dmr/dmrAes.h"
#include "dmr/dmrData.h"
#include "dmr/dmrPrivacy.h"
#include "radio/radio.h"
#include "radio/radio_aes.h"
#include "settings/settings.h"

RFOUNDRY_KEY_RAM static dmrAesState_t channel_keys;
static uint16_t channel_key_ref;
static uint8_t channel_key_system;
static bool channel_tx_allowed;
RFOUNDRY_KEY_RAM static dmrAesSeq_t aes_seq;	// the radio's MI sequence, every key
#if CONFIG_S6_CODEPLUG
// S6: a channel names Key 1-12 of the radio's key store, AES-256 only, or none. It sends only
// with that key, and of the calls that say they are encrypted it plays only those in that key; the PI header's key ID
// is the key's number, as on the UV390. The open-firmware traffic keys and the channel's tie to one are not used
static uint8_t s6_loaded;		// the key channel_keys holds, 1-12; 0 = none
static uint32_t s6_serial;		// the key store's serial when the channel took its key
#endif

#if CONFIG_S6_CODEPLUG
/*
 * S6: the start numbers (MI) of DMR AES-256 (none comes twice under a key). The MI sequence from a base of this
 * radio's own (made from its Hardware ID, no secret) is cut into blocks (dmrAesSeqBlock). A counter says which block is
 * the next one not given out yet. It has a place of its own in the data flash, two copies, the store of the SPDR call
 * counter (spdr/spdr_counter.h; DM-32: 0xF22000 and 0xF23000): a settings reset, a damaged or lost settings record, a CPS
 * Write or Restore do not reach it, and the CPS link refuses to read or write it (cps_openfw.c). A Wipe Radio leaves it
 * alone, as the SPDR one: the CPS can load the same key again.
 *
 * A block is used only once the counter past it is in the flash and read back. So a power cut
 *   - before or in that write: the old value stands, the next start takes the same block, nothing was sent from it;
 *   - after it, or in an over: the rest of the block is never used, the next start takes the block behind it;
 *   - in the erase of a full copy: the other copy holds the highest value.
 * Both copies damaged, or one that can't be read: no counter, and nothing is sent with a key ("No Key"). Never from 0.
 */
static spdr_counter_t mi_count;		// the start-up task (radio_aes_boot), then the housekeeping task alone
static bool mi_booted, mi_ok;		// radio_aes_boot ran; there is a counter and a base
static bool mi_failed;			// the last save did not land
static uint32_t mi_base;
static uint32_t mi_end;			// the counter in the flash for sure: the first block not given out
static bool mi_ready;			// block mi_end - 1 was saved at power-on and is not used yet
// A save between overs: the radio task asks, the housekeeping task writes the flash
static volatile uint32_t mi_want;	// the value to save, 0 = none
static volatile uint8_t mi_done;	// 0 not yet, 1 in the flash and read back, 2 failed

static bool mi_save(uint32_t value)
{
	return value <= DMR_AES_SEQ_BLOCKS && spdr_counter_save(&mi_count, value);
}

void radio_aes_boot(void)
{
	const hal_flash_map_t *m = storage_map();
	uint8_t id[2 * HAL_HARDWARE_ID_LEN], all0 = 0, all1 = 0xFF;
	bool have = board.system != NULL && board.system->hardware_id != NULL && board.system->hardware_id(id);

	_Static_assert(sizeof(id) == DMR_AES_KEY_BYTES, "the ID twice is a key");
	for (unsigned i = 0; have && i < HAL_HARDWARE_ID_LEN; i++) {
		all0 |= id[i];
		all1 &= id[i];
		id[HAL_HARDWARE_ID_LEN + i] = id[i];
	}
	have = have && all0 != 0 && all1 != 0xFF;	// a chip that did not answer is no ID
	if (have)
		mi_base = dmrAesSeqSeed(id, NULL, 0, 0);
	storage_lock();
	mi_ok = have && m != NULL && spdr_counter_load(&mi_count, board.flash, m->s6_mi_addr);
	mi_end = mi_ok ? mi_count.value : 0;
	mi_ready = mi_ok && mi_save(mi_end + 1u);
	storage_unlock();
	mi_end += mi_ready ? 1u : 0u;
	mi_failed = mi_ok && !mi_ready;
	mi_want = 0;
	mi_done = 0;
	mi_booted = true;
}

void radio_aes_housekeeping(void)
{
	// In this order: the radio task may run between the two and take back a request whose save failed. A value read
	// before that would be saved a second time, with nobody waiting for it
	if (mi_done != 0)
		return;
	uint32_t v = mi_want;

	if (v == 0)
		return;
	storage_lock();
	bool ok = mi_save(v);
	storage_unlock();
	mi_done = ok ? 1 : 2;
}

// The last block given out, for this radio core: its first one, or the one behind those it has
static void mi_take(void)
{
	uint32_t end = dmrAesSeqBlock(mi_base, mi_end);

	if (aes_seq.next == 0)
		dmrAesSeqStartReserved(&aes_seq, dmrAesSeqBlock(mi_base, mi_end - 1u), end);
	else
		dmrAesSeqExtend(&aes_seq, end);
}

void radio_aes_start(uint32_t saved)
{
	(void)saved;
	if (!mi_booted)
		radio_aes_boot();
	dmrAesSeqInit(&aes_seq);
	if (mi_ready)
		mi_take();
	mi_ready = false;	// once: a second start without its own save waits
}
#else
void radio_aes_start(uint32_t saved)
{
	dmrAesSeqStart(&aes_seq, saved);	// TX waits for the next reservation
}
#endif

uint8_t radio_aes_tx_deny(const channel_t *ch)
{
#if CONFIG_S6_CODEPLUG
	// No key in the slot, a slot that can't be read, a key byte that is no key: "No Key", nothing is sent
	if (ch->s6_key == 0 || ch->s6_key != s6_loaded)
		return TXDENY_AES_KEY;
	if (aes_seq.left != 0)
		return TXDENY_NONE;
	return mi_ok && !mi_failed ? TXDENY_AES_WAIT : TXDENY_AES_KEY;	// being saved, or no start number to be had
#else
	if (!ch->aes_ref || channel_key_ref != ch->aes_ref || channel_key_system != ch->system || !channel_tx_allowed)
		return TXDENY_AES_KEY;
	return aes_seq.left == 0 ? TXDENY_AES_WAIT : TXDENY_NONE;
#endif
}

#if CONFIG_S6_CODEPLUG
bool radio_aes_keys_changed(void)
{
	if (s6_serial == s6_keystore_serial())
		return false;
	s6_serial = s6_keystore_serial();
	return true;
}
#endif

bool radio_aes_configure(const channel_t *ch, dmr_call_config_t *cfg)
{
	// The call stack refuses an over it can't encrypt, even if it gets past the radio task's TX check.
	cfg->tx_crypt_required = radio_aes_channel(ch);
#if CONFIG_S6_CODEPLUG
	// S6, as the UV390 from 1.5.1: a call in the clear is muted on a channel with a key,
	// also when its slot is empty or its key byte is no key. One that says encrypted plays only through the hook
	cfg->rx_crypt_required = ch->s6_key != 0;
#endif
	if (!cfg->tx_crypt_required) {
		if (channel_key_ref != 0 || dmrAesHasKeys(&channel_keys)) {
			dmrAesClearKeys(&channel_keys);
			channel_key_ref = 0;
			channel_tx_allowed = false;
		}
#if CONFIG_S6_CODEPLUG
		s6_loaded = 0;
#endif
		return false;
	}

#if CONFIG_S6_CODEPLUG
	uint8_t key[DMR_AES_KEY_BYTES];

	(void)channel_key_system;
	(void)channel_tx_allowed;
	s6_loaded = 0;
	s6_serial = s6_keystore_serial();
	dmrAesSetKey(&channel_keys, 0, 0, 0, NULL);
	channel_keys.seq = &aes_seq;
	if (ch->s6_key >= 1 && ch->s6_key <= S6_KEYS && ch->s6_type == S6_TYPE_PLAIN && s6_keystore_get(ch->s6_key, key) &&
	    dmrAesSetKey(&channel_keys, 0, DMR_AES_ALG_AES256, ch->s6_key, key) && dmrAesSetTx(&channel_keys, 0))
		s6_loaded = ch->s6_key;
	dmrAesWipe(key, sizeof key);
	if (s6_loaded == 0) {
		dmrAesSetKey(&channel_keys, 0, 0, 0, NULL);
		return false;	// "No Key": tx_crypt_required stands and there is no hook, so nothing is sent and no encrypted call played
	}
	cfg->crypt = dmrAesCallHook;
	cfg->crypt_ctx = &channel_keys;
	cfg->tx_crypt_alg = DMR_AES_ALG_AES256;
	cfg->tx_crypt_key_id = s6_loaded;
	cfg->crypt_mi = dmrAesNewMi;
	cfg->tx_fid = DMR_PRIVACY_FID;
	cfg->tx_svc |= DMR_PRIVACY_SERVICE_OPTION;
	cfg->rx_late_alg = DMR_AES_ALG_AES256;
	cfg->rx_late_key_id = s6_loaded;
	return true;
#else
	codeplug_system_t sys;
	uint8_t block[CODEPLUG_SYS_HDR], key[DMR_AES_KEY_BYTES];
	uint8_t id = (uint8_t)(ch->aes_ref - 1);
	channel_tx_allowed = false;
	channel_key_ref = 0;
	channel_key_system = ch->system;
	dmrAesSetKey(&channel_keys, 0, 0, 0, NULL);
	if (ch->aes_ref && ch->aes_ref <= 256 && codeplug_system(ch->system, &sys, block, 0) >= 0 &&
	    sys.type == CODEPLUG_SYSTYPE_DMR_AES &&
	    codeplug_traffic_key(ch->system, DMR_AES_ALG_AES256, id, key, sizeof key) == sizeof key) {
		dmrAesSetKey(&channel_keys, 0, DMR_AES_ALG_AES256, id, key);
		dmrAesSetTx(&channel_keys, 0);
		channel_key_ref = ch->aes_ref;
		channel_tx_allowed = (sys.flags & CODEPLUG_SYS_TX) != 0;
	}
	dmrAesWipe(key, sizeof key);
	channel_keys.seq = &aes_seq;
	if (!dmrAesHasKeys(&channel_keys))
		return false;
	cfg->crypt = dmrAesCallHook;
	cfg->crypt_ctx = &channel_keys;
	if (!dmrAesTxKey(&channel_keys, &cfg->tx_crypt_alg, &cfg->tx_crypt_key_id))
		return false;
	cfg->crypt_mi = dmrAesNewMi;
	cfg->tx_fid = DMR_PRIVACY_FID;
	cfg->tx_svc |= DMR_PRIVACY_SERVICE_OPTION;
	return true;
#endif
}

bool radio_aes_data_config(const channel_t *ch, dmrDataPrivacy_t *out)
{
	if (!radio_aes_channel(ch))
		return false;
	memset(out, 0, sizeof(*out));
	out->mode = DMR_DATA_PRIVACY_BLOCK;
	return true;
}

#if CONFIG_S6_CODEPLUG
void radio_aes_poll(const channel_t *ch, uint32_t own_id, uint32_t now_ms)
{
	(void)ch;
	(void)own_id;
	(void)now_ms;
	dmrAesSeqSettle(&aes_seq);
	if (mi_done != 0) {
		mi_failed = mi_done != 1;
		if (!mi_failed) {
			mi_end = mi_want;
			mi_take();
		}
		mi_want = 0;	// a failed one is asked for again at the next poll
		mi_done = 0;
	} else if (mi_ok && mi_want == 0 && aes_seq.left < DMR_AES_SEQ_LOW && mi_end < DMR_AES_SEQ_BLOCKS) {
		mi_want = mi_end + 1u;
	}
}
#else
void radio_aes_poll(const channel_t *ch, uint32_t own_id, uint32_t now_ms)
{
	dmrAesSeqSettle(&aes_seq);
	uint32_t stored = SETTINGS_FIELD(aes_mi_res);

	if (aes_seq.pending != 0) {
		if (stored != aes_seq.pending) {
			dmrAesSeqDropPending(&aes_seq);		// overwritten by a restore: ask again
		} else if (settings_u32_is_saved(offsetof(settings_t, aes_mi_res), stored)) {
			dmrAesSeqReserved(&aes_seq, stored);
		}
		return;
	}
	// Repair a restored reservation even off AES channels, without rewinding or allocating positions.
	if (aes_seq.end != 0 && stored != aes_seq.end) {
		settings_t *st = settings_begin();
		st->aes_mi_res = aes_seq.end;
		settings_end(now_ms);
		return;
	}
	if (ch->kind != CODEPLUG_KIND_DMR_AES)
		return;
	if (aes_seq.next == 0) {
		if (!dmrAesHasKeys(&channel_keys))
			return;
		hal_chip_t chip;
		memset(&chip, 0, sizeof(chip));
		if (board.system == NULL || board.system->chip == NULL || !board.system->chip(&chip))
			memset(chip.uid, 0, sizeof(chip.uid));
		aes_seq.next = dmrAesSeqSeed(channel_keys.keys[0].key, chip.uid, own_id, now_ms);
	}
	uint32_t r = dmrAesSeqReserve(&aes_seq);
	if (r != 0) {
		settings_t *st = settings_begin();
		st->aes_mi_res = r;
		settings_end(now_ms);
	}
}
#endif
#endif
