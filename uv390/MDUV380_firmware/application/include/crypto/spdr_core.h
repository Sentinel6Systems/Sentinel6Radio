/*
 * Sentinel6 SPDR (Secure Private Digital Radio): the bit builder, pure C, no radio parts.
 * Protocol: the SPDR protocol, draft 2, and its requirements guide. Checked against the shared test vectors
 * by a host test.
 *
 *
 * Build switch ENABLE_SPDR (off in release builds until the on-air tests pass).
 *
 * All byte strings are big-endian, byte 0 first. AES is AES-256, one block, encrypt direction
 * (aes256_ecb_encrypt / aes256_ofb_keystream of dmr_aes.c). No function here keeps a key or
 * a copy of one: the caller passes the 32-byte key each time and the stack copies made by
 * the AES code are its own.
 */
#ifndef SPDR_CORE_H
#define SPDR_CORE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define SPDR_FID              0x53U   // byte 1 of every SPDR LC and PI header, in clear
// 1.5.2 (spec 5.2): byte 1 of a PI header is a mark: how long after it burst A of superframe 0 comes. The last PI header
// before the voice is always 0x53; all other bytes are the same. 0x54 is another maker's: not used, ignored.
#define SPDR_PI_60MS          SPDR_FID
#define SPDR_PI_180MS         0x55U
#define SPDR_PI_300MS         0x56U
#define SPDR_LC_BYTE0         0x00U   // always "group call" on the air; the true type is in the flags
#define SPDR_LC_BYTE2         0x40U   // the standard "encrypted" service option, nothing else

#define SPDR_RATE_2400        1U
#define SPDR_RATE_1600        2U
#define SPDR_RATE_1200        3U

// 1.5.2: three rates. The sender's channel gives the rate (byte 42, functions/
// s6_spdr_channel.h), the call's flags carry it, and a receiver plays all three without a setting. Any other value in the
// flags is a refused call (like a failed check, R41). S6_SPDR_NEG_ONE_RATE: 1.3.65's rule, a host-test control only.
static inline bool spdr_rate_ok(uint8_t rate)
{
#if defined(S6_SPDR_NEG_ONE_RATE)
#if defined(__arm__)
#error S6_SPDR_NEG_ONE_RATE is for the host tests only
#endif
	return (rate == SPDR_RATE_1200);
#else
	return ((rate >= SPDR_RATE_2400) && (rate <= SPDR_RATE_1200));
#endif
}

#define SPDR_KEYSTREAM_BYTES  126U    // one superframe: 18 frames of 7 bytes
#define SPDR_LE_WORDS         3U      // late-entry words per superframe

// AES input-block domains (7.2 table): byte 0 of every SPDR AES block.
#define SPDR_DOMAIN_P         1U
#define SPDR_DOMAIN_VOICE     2U
#define SPDR_DOMAIN_LC        3U
#define SPDR_DOMAIN_GPS_X     4U
#define SPDR_DOMAIN_GPS_MAC   5U

// c0, the secret 64-bit start number of a call (7.7).
void spdr_c0_time(uint32_t radioId, uint32_t t, uint8_t noise, uint8_t c0[8]);          // ID 24 | t 32 | noise 8
void spdr_c0_fallback(uint32_t radioId, uint32_t counter, uint32_t noise, uint8_t c0[8]); // ID 24 | counter 20 | noise 20
uint32_t spdr_c0_radio_id(const uint8_t c0[8]);                                           // bytes 0-2

// P, the keyed 64-bit permutation (7.4a): V0 = P(key, c0) goes on the air, c0 stays secret.
void spdr_p_forward(const uint8_t key[32], const uint8_t c0[8], uint8_t v0[8]);
void spdr_p_inverse(const uint8_t key[32], const uint8_t v0[8], uint8_t c0[8]);

// E = AES(key, 03 | c0 | 0...), the per-call LC block (7.2).
void spdr_lc_block(const uint8_t key[32], const uint8_t c0[8], uint8_t e[16]);

// The 9 LC bytes on the air: 00 53 40 | dst XOR E0-E2 | src XOR E3-E5.
void spdr_lc_build(const uint8_t e[16], uint32_t dst, uint32_t src, uint8_t lc9[9]);
// Receive side: the IDs from the 9 LC bytes. False if bytes 0-2 are not 00 53 40.
bool spdr_lc_open(const uint8_t e[16], const uint8_t lc9[9], uint32_t *dst, uint32_t *src);

// Reserved values on the air (7.2): 000000 and FFFC00 or above.
bool spdr_id_reserved(uint32_t id24);
bool spdr_lc_reserved(const uint8_t lc9[9]);

// The flags byte, before the XOR with E6 (7.2): rate bits 0-2, private bit 3, emergency bit 4.
uint8_t spdr_flags_make(uint8_t rate, bool privateCall, bool emergency);
// False for an unknown rate (0, 4-7) or a spare bit set (the receiver refuses the call).
bool spdr_flags_read(uint8_t flags, uint8_t *rate, bool *privateCall, bool *emergency);

// The SPDR PI header, 10 bytes: (flags XOR E6) | 53 | V0.
void spdr_pi_build(const uint8_t e[16], const uint8_t v0[8], uint8_t flags, uint8_t pi10[10]);
// V0 from a PI header; false if byte 1 is not the SPDR FID.
bool spdr_pi_v0(const uint8_t pi10[10], uint8_t v0[8]);
// 1.5.2: a received PI header with any of the three marks, set back to 0x53 (the three count as one). Returns the ms from
// it to burst A of superframe 0; 0: byte 1 is not a mark, out10 is not written.
uint32_t spdr_pi_unmark(const uint8_t in10[10], uint8_t out10[10]);
// The flags from a PI header, once E is known.
uint8_t spdr_pi_flags(const uint8_t e[16], const uint8_t pi10[10]);

// Voice: IV block 02 | c0 | l (2 bytes) | 0..., and the 126-byte keystream of superframe l
// (OFB, the first output block skipped). Frame f (0-17) takes bytes 7f to 7f+6; place i
// (0-44) of that frame is bit (7 - i mod 8) of byte i / 8.
void spdr_voice_iv(const uint8_t c0[8], uint16_t l, uint8_t iv[16]);
void spdr_voice_keystream(const uint8_t key[32], const uint8_t c0[8], uint16_t l, uint8_t ks[SPDR_KEYSTREAM_BYTES]);
static inline uint8_t spdr_keystream_bit(const uint8_t ks[SPDR_KEYSTREAM_BYTES], int frame, int place)
{
	return (uint8_t)((ks[(7 * frame) + (place / 8)] >> (7 - (place % 8))) & 1U);
}

// Late entry (protocol 7.3): the three 12-bit words of superframe l: l mod 4096, then the piece l mod 3.
// Piece 0 = V0 bytes 0-2, piece 1 = bytes 3-5, piece 2 = bytes 6-7 and the encrypted flags byte
// (flagsEnc = flags XOR E6, the same byte as PI header byte 0; T4).
void spdr_le_words(const uint8_t v0[8], uint8_t flagsEnc, uint16_t l, uint16_t words12[SPDR_LE_WORDS]);

// The late-entry receiver's flags (protocol 7.3 step 4), once V0 is complete and E is known.
// pi10: the PI header of this call if it was received, else NULL.
typedef enum
{
	SPDR_LE_FLAGS_PLAY = 0,     // *rate, *privateCall, *emergency set
	SPDR_LE_FLAGS_REFUSED,      // rate 0 or 4-7, or bits 5-7 set: the call is refused
	SPDR_LE_FLAGS_DISAGREES     // not PI header byte 0: like a piece that disagrees with V0 (collect again)
} spdrLeFlags_t;
spdrLeFlags_t spdr_le_flags(const uint8_t e[16], uint8_t flagsEnc, const uint8_t *pi10,
		uint8_t *rate, bool *privateCall, bool *emergency);
// Plain extended Golay(24,12): data on top, 11 parity bits (generator 0xC75), overall parity.
uint32_t spdr_golay24(uint16_t data12);
// The late-entry nibble of frame j (0-2) of burst b (0 = A ... 5 = F): bit 3 = place 48 ... bit 0 = place 45.
uint8_t spdr_le_nibble(const uint32_t words24[SPDR_LE_WORDS], int burst, int frame);

// The SPDR silence frame (protocol 7.2, T1): the 49 places of AMBE's silence frame (air form
// B9 E8 81 52 61 73 00 2A 6B), one per byte (0/1), place 0 first.
extern const uint8_t spdr_silence_places[49];
// A frame's 49 places as sent: places 0-44 XOR the keystream bits of the frame's own air place
// (frame 0-17 of the superframe), places 45-48 = the late-entry nibble (bit 0 = place 45 ... bit 3 =
// place 48). The FEC (protocol 4.1) comes after this. Receive: the same call with any nibble gives
// places 0-44 decrypted.
void spdr_frame_places(const uint8_t ks[SPDR_KEYSTREAM_BYTES], int frame, const uint8_t in49[49], uint8_t nibble,
		uint8_t out49[49]);
// Receive: true when decrypted places 0-44 equal the silence frame's (an erasure). Places 45-48 are not used.
bool spdr_frame_is_silence(const uint8_t places49[49]);

// The position packet's data header, 12 bytes (protocol 9.1, T6): 82 90 | LC bytes 3-5 | LC bytes 6-8 |
// 82 00 | CRC-CCITT inverted XOR CCCC. The IDs are the call's encrypted ones, never the radio's.
void spdr_data_header(const uint8_t lc9[9], uint8_t hdr12[12]);
// CRC-CCITT (0x1021, start 0, MSB first) of n bytes, inverted, XOR mask (data header: 0xCCCC).
uint16_t spdr_crc_ccitt(const uint8_t *buf, size_t n, uint16_t mask);

// Position packet content, 20 bytes: V0 | ((position 7 | MAC 5) XOR X bytes 0-11) (7.6).
void spdr_position_content(const uint8_t key[32], const uint8_t c0[8], const uint8_t v0[8],
		const uint8_t pos7[7], uint8_t content20[20]);
// The 7 position bytes of a fix (lat/lon in 1e-7 degree). Accuracy 0-7, age 0-5; age 6 or more (a fix
// older than 5 min) gives "no fix" (7 zero bytes).
void spdr_position_encode(int32_t latE7, int32_t lonE7, uint8_t accuracy, uint8_t age, uint8_t pos7[7]);
// Receiver's form check after the MAC passed: 1 = fix, 0 = no fix, -1 = refused (fix bit 0 with
// another bit set, or age 6 or 7).
int spdr_position_check(const uint8_t pos7[7]);
// T9 (1.3.62): the packet CRC-32 of ETSI TS 102 361-1 B.3.9 (0x04C11DB7, start 0, not inverted, the two octets of each
// 16-bit word swapped).
uint32_t spdr_crc32(const uint8_t *buf, size_t n);
// The two rate-1/2 blocks as sent: content20 | CRC-32 low byte first (24 bytes).
void spdr_position_blocks(const uint8_t content20[20], uint8_t blocks24[24]);
// Receive: true when the CRC-32 of the two blocks is right (content20 is then blocks24 bytes 0-19).
bool spdr_position_blocks_ok(const uint8_t blocks24[24]);

/* A call's setup at key-up (7.2 reserved rule): from c0 = ID | t | noise, take t + 1 while the LC
 * on the air would carry a reserved value. Gives c0, V0, E and the LC; *tUsed is the t taken.
 * At most maxSteps tries (each costs 9 AES blocks); false if none was usable (nothing to send). */
typedef struct
{
	uint8_t c0[8];
	uint8_t v0[8];
	uint8_t e[16];
	uint8_t lc9[9];
} spdrCall_t;

bool spdr_call_setup(const uint8_t key[32], uint32_t radioId, uint32_t t, uint8_t noise,
		uint32_t dst, uint32_t src, int maxSteps, spdrCall_t *call, uint32_t *tUsed);

/* 1.3.55 (R43, R50, R55): a call's setup from a random c0. draw() gives 8 random bytes or false (generator fault).
 * When the LC on the air would carry a reserved value, all 64 bits are drawn again: at most maxDraws draws.
 * RESERVED: maxDraws reserved values in a row; NO_RANDOM: the generator refused. Either way the call is wiped and
 * nothing is sent. spdr_call_setup() above (c0 from ID and t) is kept for the old vectors (host tests only). */
typedef bool (*spdrDraw_t)(void *ctx, uint8_t c0[8]);
typedef enum { SPDR_SETUP_OK = 0, SPDR_SETUP_RESERVED, SPDR_SETUP_NO_RANDOM } spdrSetup_t;
#define SPDR_DRAW_MAX 8

spdrSetup_t spdr_call_setup_draw(const uint8_t key[32], spdrDraw_t draw, void *ctx, int maxDraws,
		uint32_t dst, uint32_t src, spdrCall_t *call);

// Wipe a call's secrets (c0 and E) from RAM when it ends.
void spdr_call_clear(spdrCall_t *call);

#endif /* SPDR_CORE_H */
