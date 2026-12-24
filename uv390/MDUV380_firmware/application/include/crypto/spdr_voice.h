/*
 * Sentinel6 SPDR stage 3, point 5: the 49 places of a voice frame (protocol 4.2-4.6) and the frame on the air
 * (protocol 4.1: RadioFoundry ambeFec, MIT). Pure C, no radio parts. Host-tested.
 *
 * A Codec 2 frame is the packed bytes codec2_encode() writes: b0 = the most significant bit of byte 0.
 *   2400: 6 bytes (48 bits, b46-b47 spare) for one 20 ms DMR frame.
 *   1600: 8 bytes (64 bits) for a frame pair (F1 the even frame, F2 the odd one; 40 ms).
 *   1200: 6 bytes (48 bits, b47 spare) for a frame pair.
 * Places are one per byte (0/1), place 0 first. The encoders write places 0-44 and set 45-48 to 0 (the late-entry
 * bits go there when the frame is sent).
 */
#ifndef SPDR_VOICE_H
#define SPDR_VOICE_H

#include <stdint.h>
#include <stdbool.h>
#include "crypto/spdr_core.h"

#define SPDR_C2_BYTES_2400   6U
#define SPDR_C2_BYTES_1600   8U
#define SPDR_C2_BYTES_1200   6U
#define SPDR_PLACES          49U
#define SPDR_PACKED_PLACES   7U    // 49 places packed, place 0 = the most significant bit of byte 0
#define SPDR_AIR_BYTES       9U

// Codec 2 bytes of one frame (2400) or one pair (1600, 1200).
static inline uint8_t spdr_c2_bytes(uint8_t rate)
{
	return ((rate == SPDR_RATE_1600) ? SPDR_C2_BYTES_1600 : SPDR_C2_BYTES_2400);
}
// DMR frames per Codec 2 frame.
static inline uint8_t spdr_frames_per_c2(uint8_t rate)
{
	return ((rate == SPDR_RATE_2400) ? 1U : 2U);
}

// Send side.
void spdr_places_2400(const uint8_t c2[SPDR_C2_BYTES_2400], uint8_t p[SPDR_PLACES]);
void spdr_places_pair(uint8_t rate, const uint8_t *c2, uint8_t f1[SPDR_PLACES], uint8_t f2[SPDR_PLACES]);

// Receive side (stage 4 uses these; the tests use them now). The 2400 decoder sets L7.4 (b37) and the spare bits to 0.
// The pair decoders take each frame's places and whether its C0 decoded (R27): 1600 uses a copy only when its parity
// agrees, 1200 always. They return false when a frame's places 0-11 are lost (an erasure).
void spdr_unplaces_2400(const uint8_t p[SPDR_PLACES], uint8_t c2[SPDR_C2_BYTES_2400]);
bool spdr_unplaces_pair(uint8_t rate, const uint8_t f1[SPDR_PLACES], bool f1C0ok, const uint8_t f2[SPDR_PLACES], bool f2C0ok,
		uint8_t *c2);

// Places 0-48 <-> 7 bytes (the encoder's queue).
void spdr_places_pack(const uint8_t p[SPDR_PLACES], uint8_t packed[SPDR_PACKED_PLACES]);
void spdr_places_unpack(const uint8_t packed[SPDR_PACKED_PLACES], uint8_t p[SPDR_PLACES]);

// One frame on the air: places 0-44 encrypted with the frame's own air place (frame 0-17 of the superframe whose
// keystream is ks), places 45-48 = the late-entry nibble, then ambeFec (protocol 4.1) into 9 air bytes.
void spdr_frame_air(const uint8_t ks[SPDR_KEYSTREAM_BYTES], int frame, const uint8_t clear49[SPDR_PLACES], uint8_t nibble,
		uint8_t air9[SPDR_AIR_BYTES]);
// The SPDR silence frame at its air place (R30).
void spdr_silence_air(const uint8_t ks[SPDR_KEYSTREAM_BYTES], int frame, uint8_t nibble, uint8_t air9[SPDR_AIR_BYTES]);

#endif
