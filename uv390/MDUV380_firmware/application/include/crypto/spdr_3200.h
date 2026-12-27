/*
 * Sentinel6 SPDR at 3200 in both time slots (spec 8b.16), pure C, no radio parts: the format, one call on the send side
 * and one on the receive side. The other rates (spdr_tx, spdr_rx, spdr_voice) are not touched by it.
 * Host-tested.
 *
 * Slot 2 has the voice, slot 1 the repair bits of the block two blocks (240 ms) before. A block is 120 ms: two bursts of each slot,
 * 6 codec frames. Everything on the air is encrypted before the checks and the repair bits are made from it.
 *
 * Each of the two sides is for ONE context (one task, or one interrupt). On the radio the receive interrupt puts what it
 * hears into a line, and the voice task gives it to the receiver: a block takes the task about 432 x 64 steps.
 */
#ifndef SPDR_3200_H
#define SPDR_3200_H

#include <stdint.h>
#include <stdbool.h>
#include "crypto/spdr_core.h"

#define SPDR_RATE_3200         4U
#define SPDR32_DOMAIN_VOICE    6U    // byte 0 of the AES block: no other rate has this stream
#define SPDR32_KS_BYTES        144U  // one round: 18 frames of 8 bytes
#define SPDR32_FRAME           8U
#define SPDR32_FRAMES_BLOCK    6U
#define SPDR32_STEPS           432U
#define SPDR32_BURST_BITS      216U
#define SPDR32_LATER           2U    // the repair bits of block n are sent during block n + 2
#define SPDR32_START_PERIODS   9U    // P1 to P9; the voice starts in P10

/* The countdown of a key block, by the ms from it to burst A of round 0 of the SAME slot. The only place of these values.
 * No maker has the four of slot 1 in the ETSI list (spec 8b.16). */
#define SPDR32_CD_60MS         0x53U // slot 2: as at the other rates
#define SPDR32_CD_180MS        0x55U
#define SPDR32_CD_300MS        0x56U
#define SPDR32_CD_120MS        0x59U // slot 1
#define SPDR32_CD_240MS        0x5AU
#define SPDR32_CD_360MS        0x5BU
#define SPDR32_CD_480MS        0x5CU

extern const uint8_t spdr32_silence[SPDR32_FRAME]; // an all-zero frame is loud: never use it

// The format
bool spdr32_countdown_read(uint8_t cd, uint32_t *msToVoice, uint8_t *slot); // false: not a countdown
void spdr32_keystream(const uint8_t key[32], const uint8_t c0[8], uint16_t round, uint8_t ks[SPDR32_KS_BYTES]);
uint8_t spdr32_crc6(const uint8_t enc48[48]);
uint32_t spdr32_crc24(const uint8_t *bits, unsigned n);                     // one bit in each byte
void spdr32_late_bits(uint16_t round, const uint8_t v0[8], uint8_t flagsEnc, uint8_t bits108[108]);
// One block: 48 encrypted bytes and its 36 late join bits -> 2 bursts of slot 2 and 2 of slot 1, 27 air bytes each
void spdr32_block_make(const uint8_t enc48[48], const uint8_t late36[36], uint8_t voice[2][27], uint8_t repair[2][27]);

// What is sent in P1 to P9
typedef enum { SPDR32_HEADER = 0, SPDR32_KEY, SPDR32_LOCATION } spdr32What_t;
// info: the countdown byte of a key block, or the part (0-2) of the location packet
spdr32What_t spdr32_start_plan(unsigned period, uint8_t slot, bool gps, uint8_t *info);

/* ---- The sender. Bursts are asked for in the order of the air: spdr32_tx_burst() for slot 1, then slot 2, from P10 on. */
#define SPDR32_TXQ             16U   // codec frames waiting (320 ms); a power of 2

typedef struct
{
	const uint8_t *key;
	spdrCall_t call;
	uint8_t flagsEnc;
	uint8_t pi10[10];                 // byte 1: spdr32_tx_pi() writes the countdown
	uint32_t half;                    // the next half period: 2 x period from P10 + (slot - 1)
	uint8_t ks[SPDR32_KS_BYTES];
	uint8_t late[108];
	uint8_t voice[2][27];             // of the block on the air
	uint8_t repair[SPDR32_LATER + 1U][2][27]; // by block number modulo 3
	bool blockVoice[3];               // the blocks of this round: not only silence
	bool voiceSent;
	bool active;
	bool runs;                        // the last block was full of sound
	bool closing;                     // PTT is up: what waits goes out, then silence
	uint8_t q[SPDR32_TXQ][SPDR32_FRAME];
	volatile uint8_t qIn, qOut;
	uint32_t framesVoice, framesSilence, framesDropped;
} spdr32Tx_t;

spdrSetup_t spdr32_tx_setup(spdr32Tx_t *tx, const uint8_t *key, spdrDraw_t draw, void *ctx, uint32_t dst, uint32_t src, bool privateCall);
void spdr32_tx_pi(const spdr32Tx_t *tx, uint8_t countdown, uint8_t pi10[10]);
bool spdr32_tx_push(spdr32Tx_t *tx, const uint8_t c2[SPDR32_FRAME]); // false: the line is full (counted)
void spdr32_tx_burst(spdr32Tx_t *tx, uint8_t slot, uint8_t out27[27], uint8_t *letter);
void spdr32_tx_closing(spdr32Tx_t *tx, bool closing);
// The next burst starts a round, no frame waits, and the last two blocks were silence: now the end mark may be sent.
bool spdr32_tx_may_end(const spdr32Tx_t *tx);
void spdr32_tx_end(spdr32Tx_t *tx);

/* ---- The receiver */
#define SPDR32_RX_RING         16U   // bursts kept, both slots (480 ms); a power of 2
#define SPDR32_RX_CANDS        3U
#define SPDR32_RXQ             24U   // codec frames for the voice task: 4 blocks
#define SPDR32_RX_LOST_MS      390U
#define SPDR32_RX_HOLD_MS      150U  // so much longer if a slot 1 burst still waits for its block
#define SPDR32_RX_SLIP_MS      14    // a burst further than this off the 30 ms grid is another call's
#define SPDR32_RX_LATE_MISS    5U    // a slot 2 burst with more of its 18 late join bits wrong counts as missing (the DM32 has the same three)
#define SPDR32_RX_CLEAN_MISS   2U    // more than this: a block that is not good is repaired again without the burst
#define SPDR32_RX_FIT_MISS     3U    // up to this the burst keeps the call alive
#define SPDR32_RX_WRONG_ONE_IN 4U    // a repaired block is good with at most 1/4 of the repair bits heard wrong
#define SPDR32_RX_KEYBLOCK_MS  2000U // a key block waits this long for a call header

typedef struct
{
	int32_t at;                       // half periods, -1: empty
	uint8_t letter;
	bool bad;                         // slot 2: not this call's
	uint8_t miss;                     // slot 2: wrong late join bits, of 18
	int8_t soft[SPDR32_BURST_BITS];   // in the order of the air; above 0: a 1, 0: unknown
} spdr32Heard_t;

typedef struct { uint8_t v0[8]; uint8_t flagsEnc; uint32_t aMs; uint16_t round; bool have; } spdr32Open_t;

typedef struct
{
	const uint8_t *key;               // NULL: nothing is opened
	uint32_t ownId, contactId;
	const uint32_t *groups;
	int numGroups;

	bool playing;
	spdrCall_t call;
	uint8_t flagsEnc;
	uint32_t dst, src;
	bool privateCall;
	uint8_t callNo;
	uint8_t v0Seen[8];                // the last start number whose flags say 3200 (public bytes)

	uint8_t lc[SPDR32_RX_CANDS][9];
	uint8_t numLc, nextLc;
	spdr32Open_t open;                // the newest key block or late join that waits for its call header

	bool haveGrid;
	uint32_t gridMs;                  // of half period 0 (playing: slot 1, burst A of round lBase)
	int32_t lastAt;
	uint16_t lBase;
	uint32_t block;                   // the next block to repair, from lBase
	uint32_t fitMs;                   // the last burst that fitted, or the time the first voice is due
	uint16_t ksRound;
	bool ksValid;
	uint8_t ks[SPDR32_KS_BYTES];
	spdr32Heard_t ring[SPDR32_RX_RING];

	uint8_t q[SPDR32_RXQ][SPDR32_FRAME + 1U]; // + 1: good
	uint8_t qIn, qOut, qCount;
	uint8_t last[SPDR32_FRAME];
	bool haveLast;
	uint8_t erasures;

	int16_t lu[SPDR32_STEPS], lp[SPDR32_STEPS];
	uint8_t path[SPDR32_STEPS][8];
	int32_t metric[2][64];

	uint32_t blocksGood, blocksBad, blocksNoSlot1, blocksOnlySlot1, slot1Foreign, slot2Foreign, joinsLate, timeouts, framesDropped;
} spdr32Rx_t;

typedef enum { SPDR32_NONE = 0, SPDR32_PLAY, SPDR32_REPEAT, SPDR32_MUTE } spdr32Sound_t;

void spdr32_rx_channel(spdr32Rx_t *rx, const uint8_t *key, uint32_t ownId, uint32_t contactId, const uint32_t *groups, int numGroups);
// The three kinds of headers, with good check bytes. ms: when the burst was reported (the same delay for all kinds)
void spdr32_rx_lc(spdr32Rx_t *rx, const uint8_t lc9[9], uint32_t ms);
void spdr32_rx_pi(spdr32Rx_t *rx, const uint8_t pi10[10], uint32_t ms);
bool spdr32_rx_terminator(spdr32Rx_t *rx, const uint8_t lc9[9], uint32_t ms); // true: it ended the call
// A voice burst of either slot. The receiver finds the slot by the time; letter 0 (A) to 5 (F)
void spdr32_rx_burst(spdr32Rx_t *rx, uint8_t letter, const int8_t soft216[SPDR32_BURST_BITS], uint32_t ms);
// Often (every few ms): repairs the block that is due, ends a lost call
void spdr32_rx_run(spdr32Rx_t *rx, uint32_t ms);
// The next 20 ms. REPEAT: c2 is the last good frame, to be played at gainQ8 / 256. MUTE: silence, do not decode
spdr32Sound_t spdr32_rx_take(spdr32Rx_t *rx, uint8_t c2[SPDR32_FRAME], uint16_t *gainQ8);
void spdr32_rx_end(spdr32Rx_t *rx);

#endif
