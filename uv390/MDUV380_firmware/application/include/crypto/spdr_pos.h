/*
 * Sentinel6 1.3.63: the SPDR position packet on the air (protocol 9). Pure C, no radio parts; host-tested.
 *
 *
 * Send side
 *   spdr_pos_own_feed()  the radio's own fix, every GPS position (gps.c); kept in RAM, never sent as it is
 *   spdr_pos_latch()     the 7 position bytes at the end of the over (9.2): latched once per call
 *   spdr_pos_packet()    the 3 bursts after the terminator: data header 12 | rate-1/2 block 12 | block 12
 * Receive side
 *   spdr_pos_asm_feed()  the 3 bursts as the chip gives them; true when a packet is whole
 *   spdr_pos_open()      9.3: CRC-32, V0 -> c0, E, the IDs, the position, the 5-byte MAC, the form
 *
 * Until 1.3.65 a received position was shown live on the CALL card only (from 1.3.66 Last Heard keeps it too).
 * Nothing here keeps a key; c0, E, X and the MAC are wiped before returning.
 */
#ifndef SPDR_POS_H
#define SPDR_POS_H

#include <stdint.h>
#include <stdbool.h>
#include "crypto/spdr_core.h"

#define SPDR_POS_BURST_BYTES  12U
#define SPDR_POS_PACKET_BYTES 36U     // header 12 | block 1 12 | block 2 12
#define SPDR_POS_BURSTS        3U
#define SPDR_POS_DT_HEADER     6      // DMR data type: data header
#define SPDR_POS_DT_RATE12     7      // DMR data type: rate 1/2 data
#define SPDR_POS_GAP_MS       90U     // the bursts come 60 ms apart (every other slot); one further apart starts over
#define SPDR_POS_UERE_M        5U     // accuracy: HDOP x 5 m (a usual range error for a single receiver)

typedef struct
{
	bool have;          // a fix was fed since the GPS was switched on
	int32_t latE7;
	int32_t lonE7;
	bool hasHdop;
	uint16_t hdop100;   // HDOP x 100 (gpsData.AccuracyInCm)
	uint32_t ms;        // uptime of that fix
} spdrPosOwn_t;

void spdr_pos_own_feed(spdrPosOwn_t *o, uint32_t now, double latDeg, double lonDeg, bool hasHdop, uint16_t hdop100);
void spdr_pos_own_clear(spdrPosOwn_t *o);
// 9.2 accuracy (0 under 2 m ... 6 more than 200 km, 7 unknown) and age (0 under 5 s ... 5 under 5 min, 6 older)
uint8_t spdr_pos_accuracy(bool hasHdop, uint16_t hdop100);
uint8_t spdr_pos_age(uint32_t ageMs);
// The 7 bytes at the end of the over: no fix fed, or a fix older than 5 min = "no fix" (all zero)
void spdr_pos_latch(const spdrPosOwn_t *o, uint32_t now, uint8_t pos7[7]);

// The packet of the call (its c0, V0 and LC) with the latched position
void spdr_pos_packet(const uint8_t key[32], const spdrCall_t *call, const uint8_t pos7[7],
		uint8_t out[SPDR_POS_PACKET_BYTES]);

typedef struct
{
	uint8_t n;                                // bytes held: 0, 12, 24
	uint8_t buf[SPDR_POS_PACKET_BYTES];
	uint32_t lastMs;
} spdrPosAsm_t;

// A data burst of an SPDR channel (dt 6 or 7, 12 bytes). A data header of the position form starts a packet; each
// rate-1/2 block must follow the burst before within SPDR_POS_GAP_MS. True: out holds a whole packet (the collector
// is wiped). Anything out of order wipes what was held.
bool spdr_pos_asm_feed(spdrPosAsm_t *a, int dt, const uint8_t in12[SPDR_POS_BURST_BYTES], uint32_t now,
		uint8_t out[SPDR_POS_PACKET_BYTES]);
void spdr_pos_asm_wipe(spdrPosAsm_t *a);

typedef enum
{
	SPDR_POS_OPEN_FIX = 0,    // *dst, *src, *latE7, *lonE7 set
	SPDR_POS_OPEN_NO_FIX,     // the MAC passed, "no fix" inside: nothing is shown (*dst, *src set)
	SPDR_POS_OPEN_BAD         // form, CRC-32, MAC or the position's form: nothing shown, no message
} spdrPosOpen_t;

// 9.3 without the destination match (the radio's channel does that). key NULL: BAD.
spdrPosOpen_t spdr_pos_open(const uint8_t *key, const uint8_t pkt[SPDR_POS_PACKET_BYTES], uint32_t *dst, uint32_t *src,
		int32_t *latE7, int32_t *lonE7);

// The 7 position bytes back to degrees x 1e7 (the centre of the 180 / 2^24 degree unit)
void spdr_pos_decode(const uint8_t pos7[7], int32_t *latE7, int32_t *lonE7);

#endif
