// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR (Secure Private Digital Radio): the bit builder. Pure C, no RTOS calls, no allocation, no radio parts.
 * The numbers in brackets (7.1 and so on) are the sections of the SPDR protocol.
 *
 * One secret 64-bit random start number c0 per over (7.1, 7.4). It has no fields: nothing may ever read a part of
 * it. Only V0 = P(key, c0) is sent, P a keyed permutation. Everything else is keyed from c0, each use with its own
 * first byte (the domain table of 6.1):
 *
 *   domain 1  the round function of P            1 | half (4 bytes) | 0 0 0 0 | round | 0...
 *   domain 2  the voice IV of superframe l       2 | c0 (8 bytes)   | l (2 bytes) | 0...
 *   domain 3  E: the IDs and flags mask          3 | c0             | 0...
 *   domain 4  X: the position packet's mask      4 | c0             | 0...
 *   domain 5  the position packet's MAC          5 | c0             | plain position (7 bytes)
 *
 * c0 and l are big-endian. E, X and the MAC are AES-256(key, block); the voice IV is the block itself, the start
 * of the OFB keystream of its superframe.
 */
#ifndef S6_SPDR_CORE_H
#define S6_SPDR_CORE_H

#include <stdbool.h>
#include <stdint.h>
#include "dmr/dmrAes.h"		// AES-256 (FIPS-197), encryption only
#include "spdr/spdr_rng.h"

#define SPDR_FID		0x53	// LC byte 1 and PI header byte 1 (2.1)
// The countdown: a PI header's byte 1 says when the voice starts after it. Any other value is no PI header of
// ours (0x54 is another maker's)
#define SPDR_PI_60MS		SPDR_FID	// the last one of a start
#define SPDR_PI_180MS		0x55u
#define SPDR_PI_300MS		0x56u
#define SPDR_LC_FLCO		0x00	// LC byte 0, always: the true call type travels encrypted (2)
#define SPDR_LC_SVC		0x40	// LC byte 2, always: the standard "encrypted" bit and nothing else (2)
#define SPDR_LC_BYTES		9
#define SPDR_PI_BYTES		10

#define SPDR_RATE_2400		1	// the rate field of the flags (2); 0 is not used, 5-7 are reserved
#define SPDR_RATE_1600		2	// the standard one
#define SPDR_RATE_1200		3
#define SPDR_RATE_3200		4	// in both time slots (spdr_32.h)
#define SPDR_RATE_STANDARD	SPDR_RATE_1600
// An over goes out at its channel's rate; its flags name it, so a receiver plays all of them without a setting. A code that
// is none of them is refused like a call under another key
static inline uint8_t spdr_rate_or_standard(uint8_t v)	// what the channel record's byte 42 says
{
	return v == SPDR_RATE_2400 || v == SPDR_RATE_1200 || v == SPDR_RATE_3200 ? v : SPDR_RATE_STANDARD;
}

#define SPDR_L_MOD		4096u	// l is sent mod 4096: SPDR calls end before 24 minutes (7.3)
#define SPDR_LE_WORDS		3	// late-entry data words a superframe, 12 bits each (7.3)

enum {
	SPDR_DOMAIN_P_ROUND = 1,
	SPDR_DOMAIN_VOICE_IV = 2,
	SPDR_DOMAIN_E = 3,
	SPDR_DOMAIN_GPS_X = 4,
	SPDR_DOMAIN_GPS_MAC = 5,
};

typedef struct {
	aes256_ctx_t aes;
} spdr_key_t;

// What the flags byte says once decrypted (6.3)
typedef struct {
	uint8_t rate;		// SPDR_RATE_*
	bool private_call;	// false = group call
	bool emergency;		// the hidden emergency flag
} spdr_flags_t;

void spdr_key_init(spdr_key_t *k, const uint8_t key[DMR_AES_KEY_BYTES]);
void spdr_key_wipe(spdr_key_t *k);

// --- The start number on the air (7.1) ---
// V0 = P(key, c0) and back: an 8-round Feistel network on 32 + 32 bits, the round function AES-256 over a domain 1
// block, cut to its first 32 bits
uint64_t spdr_p(const spdr_key_t *k, uint64_t c0);
uint64_t spdr_p_inv(const spdr_key_t *k, uint64_t v0);

// --- The blocks keyed from c0 (6.1) ---
void spdr_e(const spdr_key_t *k, uint64_t c0, uint8_t e[16]);
void spdr_voice_iv(uint64_t c0, uint16_t l, uint8_t iv[16]);
void spdr_gps_x(const spdr_key_t *k, uint64_t c0, uint8_t x[16]);
void spdr_gps_mac(const spdr_key_t *k, uint64_t c0, const uint8_t position[7], uint8_t mac[16]);

// --- The LC (5, 6.2): 00 53 40, then destination and source XOR E0-E5 ---
void spdr_lc_build(const uint8_t e[16], uint32_t dst, uint32_t src, uint8_t lc[SPDR_LC_BYTES]);
// The three clear bytes are SPDR's: the mark a receiver routes by
bool spdr_lc_is_spdr(const uint8_t lc[SPDR_LC_BYTES]);
void spdr_lc_open(const uint8_t e[16], const uint8_t lc[SPDR_LC_BYTES], uint32_t *dst, uint32_t *src);
// A value a repeater or a radio may treat as special: 0 and the top range 0xFFFC00-0xFFFFFF (6.2)
bool spdr_id_reserved(uint32_t id24);
// The encrypted destination and source of this LC are both usable on the air
bool spdr_lc_air_ok(const uint8_t lc[SPDR_LC_BYTES]);

// --- The flags and the PI header (6.3, 6.4): flags XOR E6 | 53 | V0 (8 bytes) ---
// False: a rate that is none of ours
bool spdr_flags_pack(const spdr_flags_t *f, uint8_t *plain);
bool spdr_flags_unpack(uint8_t plain, spdr_flags_t *f);
bool spdr_pi_build(const uint8_t e[16], uint64_t v0, const spdr_flags_t *f, uint8_t pi[SPDR_PI_BYTES]);
// False: not an SPDR PI header (byte 1). The flags are still encrypted: open them once E is known
bool spdr_pi_parse(const uint8_t pi[SPDR_PI_BYTES], uint64_t *v0, uint8_t *flags_enc);
bool spdr_pi_flags_open(const uint8_t e[16], uint8_t flags_enc, spdr_flags_t *f);

// --- An over (6.2, 7.1): everything its start number gives ---
typedef struct {
	uint64_t c0, v0;
	uint8_t e[16];
	uint8_t lc[SPDR_LC_BYTES];
} spdr_over_t;
// False: with this c0 an encrypted ID would be a reserved value, so it is not used and *o is wiped (about 1 in 8,000)
bool spdr_over_make(const spdr_key_t *k, uint64_t c0, uint32_t dst, uint32_t src, spdr_over_t *o);
#define SPDR_DRAWS	8	// start numbers drawn before an over is given up
// An over with a fresh start number from the hardware generator, drawn again (all 64 bits) while an encrypted ID is
// reserved. False: the generator failed, or SPDR_DRAWS reserved draws in a row. *o is wiped, nothing may be sent
bool spdr_over_draw(const spdr_key_t *k, spdr_rng_t *rng, uint32_t dst, uint32_t src, spdr_over_t *o);

// --- Late entry (7.3): each superframe carries l and one 24-bit piece, piece = l mod 3 ---
// Piece 0 = V0 bits 63-40, piece 1 = bits 39-16, piece 2 = bits 15-0 and the encrypted flags byte (PI header byte 0).
// The three 12-bit data words of superframe l: l mod 4096, then the piece (each goes into one Golay(24,12) word)
void spdr_le_words(uint64_t v0, uint8_t flags_enc, uint16_t l, uint16_t w[SPDR_LE_WORDS]);

typedef struct {
	uint64_t v0;		// the pieces heard so far, in place
	uint8_t flags_enc;	// with piece 2
	uint8_t have;		// bit n: piece n heard
	bool conflict;		// a piece disagreed with one heard before
} spdr_le_rx_t;
void spdr_le_reset(spdr_le_rx_t *r);
// A superframe's words. Returns l. *complete: all three pieces are in and none disagreed (v0 and flags_enc are whole)
uint16_t spdr_le_push(spdr_le_rx_t *r, const uint16_t w[SPDR_LE_WORDS], bool *complete);

// --- Late entry on the air (7.3): each 12-bit word in one extended Golay(24,12) word, the plain code the AMBE
// frame's C0 uses (data on top, no flipped parity bits). Word f rides in frame f of every burst; burst A carries the
// word's top nibble, burst F its lowest. In a frame the nibble's bit 3 is place 48, bit 0 place 45 ---
#define SPDR_LE_MAX_ERRORS	2	// a word that needed more corrections is not used
uint32_t spdr_le_golay(uint16_t data12);
// The three nibbles (frames 0, 1, 2) of burst 0-5 (A-F) of superframe l
void spdr_le_air(uint64_t v0, uint8_t flags_enc, uint16_t l, uint8_t burst, uint8_t nib[SPDR_LE_WORDS]);

typedef struct {
	uint32_t word[SPDR_LE_WORDS];
	uint8_t bursts;		// bit b: burst b is in
} spdr_le_air_rx_t;
void spdr_le_air_reset(spdr_le_air_rx_t *r);
void spdr_le_air_push(spdr_le_air_rx_t *r, uint8_t burst, const uint8_t nib[SPDR_LE_WORDS]);
// The superframe's three data words. False: a burst is missing, or a word needed more than SPDR_LE_MAX_ERRORS
// corrections: the superframe's late-entry data is not used
bool spdr_le_air_words(const spdr_le_air_rx_t *r, uint16_t w[SPDR_LE_WORDS]);

// --- The voice keystream (6.5): OFB from the IV block 02 | c0 | l, the first block skipped; burst b (0-5) takes 21
// bytes, 7 for each of its frames; the first 45 bits of a frame's 7, MSB first, go onto places 0-44 ---
#define SPDR_VOICE_PLACES	45
#define SPDR_FRAME_BYTES	9	// a 20 ms frame on the air, FEC-coded and interleaved as AMBE+2 is on DMR (4.1)
void spdr_voice_ks(const spdr_key_t *k, uint64_t c0, uint16_t l, uint8_t burst, uint8_t ks[DMR_AES_BURST_KS_BYTES]);
// A frame for the air, in place: places 0-44 XOR the frame's 7 keystream bytes, the late-entry nibble in 45-48
void spdr_frame_seal(uint8_t frame[SPDR_FRAME_BYTES], const uint8_t ks[DMR_AES_FRAME_KS_BYTES], uint8_t nib);
// And back, error-corrected (4.1). Places 45-48 are not voice and are handed on as 0, but for place 45: set when the
// frame's C0 was past correcting (an erasure: a 1200 pair may still take its first 12 places from the other frame)
#define SPDR_PLACE_C0_LOST	45
void spdr_frame_open(uint8_t frame[SPDR_FRAME_BYTES], const uint8_t ks[DMR_AES_FRAME_KS_BYTES]);

// --- The flags of a call joined late (7.3 step 4), once V0 and with it E are known ---
typedef enum {
	SPDR_LE_FLAGS_OK,
	SPDR_LE_FLAGS_REFUSED,		// a rate or a spare bit we don't know: not played
	SPDR_LE_FLAGS_DISAGREE,		// not the PI header's byte 0: like a piece that disagrees, the collection starts again
} spdr_le_flags_t;
// pi0: byte 0 of the call's PI header, or -1 when none was received
spdr_le_flags_t spdr_le_flags(const uint8_t e[16], uint8_t flags_enc, int pi0, spdr_flags_t *f);

#endif
