/*
 * S6 1.3.44: MOTOTRBO Basic and Vertex Enhanced Privacy, to talk with Vertex Standard EVX-534 radios. The names
 * are the ones the makers' own programs use.
 *
 *
 * Both are a FIXED pattern XORed onto the 49 decoded AMBE+2 voice bits (b49[0..48], the order the S6 AES uses), the
 * same on every frame of every call. Nothing about the key goes over the air: no PI header, no MI, no key id; the
 * voice LC says FID 0x10, Service Options 0x40.
 * - MOTOTRBO Basic: the key is an index 1..255 into the Basic Privacy table (16-bit values). The value, repeated three
 *   times, is the 48-bit pattern; in the first (top) copy bits 4-7 of its low byte are clear. Voice bits 0..47 are
 *   XORed, bit 48 never. Every frame, silence included.
 * - Vertex Enhanced Privacy: a 40-bit key (10 hexadecimal digits, 1..FFFFFFFFFE). RC4 keyed with its 5 bytes (most
 *   significant first, nothing added, nothing dropped) gives 4 bytes; each picks one entry of the same table; the four
 *   16-bit entries, first on top, are a 64-bit pattern. Voice bit i is XORed with pattern bit i (from the top) for
 *   i = 0..48 except 8..11. A frame equal to the AMBE+2 silence frame is left alone.
 *
 * S6 1.3.46: TYT Basic, to talk with stock TYT radios on their "Basic" privacy.
 * Read from the air with a receiver: the 16-bit key value as the
 * TYT CPS shows it, bit-reversed (its least significant bit first), repeated over the 216 payload bits of each voice
 * burst in air order (the sync not counted), starting again with every burst. It is applied to the channel bits, so
 * BEFORE the AMBE+2 error protection on TX and before its decoding on RX: not to the 49 voice bits. The voice LC says
 * FID 0x00, Service Options 0x00, as the stock TYT sends it; no PI header. It is weak: the value can be found from the
 * air in seconds without the key. The HR-C6000's 27-byte voice page holds the 216 bits in air order, the first bit at
 * bit 7 of byte 0 (the same page SPDR fills, SPDR protocol section 4.1).
 *
 * No hardware here: host-tested. The RAM key store and the call state are in
 * crypto/dmr_aes_hook.c.
 */
#ifndef _S6_PRIVACY_H_
#define _S6_PRIVACY_H_

#include <stdbool.h>
#include <stdint.h>

// The key type: the stock TYT key table's type field (byte 0 of a 100-byte entry). 0x04 and 0x07 are stock AES-256,
// 0x01 stock ARC4, 0x03 stock AES-128. 0x10 and 0x11 are S6's own.
#define S6_KEY_TYPE_AES256         0x04
#define S6_KEY_TYPE_MOTOTRBO_BASIC 0x10
#define S6_KEY_TYPE_VERTEX_EP      0x11
#define S6_KEY_TYPE_TYT_BASIC      0x12 // S6 1.3.46: stock TYT "Basic" privacy (section TYT Basic below)

#define S6_PRIV_SILENCE56          0xF801A99F8CE080ULL // the AMBE+2 silence frame's bits, top first (as dmr_aes.c)

bool s6PrivTypeIs(uint8_t type);                          // MOTOTRBO Basic, Vertex Enhanced Privacy or TYT Basic
// A key value as the key load carries it (32 bytes): Basic = [index 1..255, 0 x 31]; Enhanced = [5 key bytes, most
// significant first, 0 x 27], the key 1..FFFFFFFFFE; TYT Basic = [the 4-hex value, most significant byte first, 0 x 30],
// 0001..FFFF
bool s6PrivKeyValid(uint8_t type, const uint8_t *value32);
// The call's fixed pattern, voice bit 0 at bit 63. 0 for a type that is not one of these, or a value that is not valid.
// TYT Basic: the 16-bit air word (the value bit-reversed: air bit 0 of each 16 at bit 15), in the low 16 bits.
uint64_t s6PrivPattern(uint8_t type, const uint8_t *value32);
// XOR the pattern onto one frame's 49 voice bits (b49[i] = 0 or 1), in place. TX and RX are the same. TYT Basic: nothing
// (it works on the burst, s6PrivApplyBurst).
void s6PrivApply(uint8_t type, uint64_t pattern, uint16_t *b49);
// S6 1.3.46, TYT Basic: XOR the 16-bit air word, repeated, onto one burst's 27 bytes (216 air bits), in place, from its
// first bit. TX and RX are the same.
void s6PrivApplyBurst(uint16_t airWord, uint8_t *burst27);

// RC4, written new from the public algorithm: n output bytes of the cipher keyed with key[0..keyLen-1]
void s6PrivRc4(const uint8_t *key, int keyLen, uint8_t *out, int n);
// The Basic Privacy table (third-party data, see s6_privacy.c)
uint16_t s6PrivBasicTable(uint8_t index);

#endif
