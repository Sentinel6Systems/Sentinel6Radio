/*
 * Sentinel6 SPDR stage 3, points 4-6: one SPDR call on the send side, pure C (no radio parts).
 * Host-tested.
 *
 * spdr_tx_setup_draw()  1.3.55: c0 from the hardware random generator (R50, R55), drawn again on a reserved value
 *                   (R43); V0, E, the encrypted LC and the PI header (R35, R38). The radio uses this one.
 * spdr_tx_setup()   the old form, c0 from the radio ID and t (protocol 7.1 before 1.3.55): host tests and the old
 *                   vectors only (not linked into the radio image).
 * spdr_tx_push()    the encoder side: one Codec 2 frame (2400) or one pair frame (1600, 1200) into the line.
 * spdr_tx_burst()   the burst side (interrupt): the 27 voice bytes of burst A-F, frame by frame at its air place
 *                   (R30, R31, R42, R52): a frame with nothing ready goes out as the encrypted silence frame.
 * spdr_tx_end()     wipes the call.
 * The key is held as a pointer to the radio's key store, never copied.
 */
#ifndef SPDR_TX_H
#define SPDR_TX_H

#include <stdint.h>
#include <stdbool.h>
#include "crypto/spdr_core.h"
#include "crypto/spdr_voice.h"

#define SPDR_TXQ_FRAMES   16U   // DMR frames waiting (320 ms); a power of 2
#define SPDR_TXQ_ENTRY     8U   // 7 bytes of places + 1 tag

typedef enum { SPDR_TX_OK = 0, SPDR_TX_RESERVED, SPDR_TX_BAD, SPDR_TX_NO_RANDOM } spdrTxSetup_t; // 1.3.55: + NO_RANDOM

typedef struct
{
	const uint8_t *key;         // the key in the radio's key store (32 bytes)
	spdrCall_t call;            // c0, V0, E, LC
	uint8_t pi10[10];
	uint8_t rate;               // SPDR_RATE_2400 / 1600 / 1200
	uint8_t flagsEnc;           // flags XOR E6 (PI header byte 0, late-entry piece 2)
	uint16_t l;                 // superframe number of the next burst A
	bool voiceSent;             // a voice burst of this call was made: its keystream is used, the call never starts again
	uint8_t ks[SPDR_KEYSTREAM_BYTES];
	uint32_t w24[SPDR_LE_WORDS];
	uint8_t q[SPDR_TXQ_FRAMES][SPDR_TXQ_ENTRY];
	volatile uint8_t qIn;       // written by the encoder only
	volatile uint8_t qOut;      // written by the burst side only
	uint32_t framesVoice;       // counts (tests, diagnostics)
	uint32_t framesSilence;
	uint32_t framesDropped;     // encoder frames the full line could not take
	volatile bool active;
} spdrTx_t;

spdrTxSetup_t spdr_tx_setup(spdrTx_t *tx, const uint8_t *key, uint32_t radioId, uint32_t t, uint8_t noise,
		uint32_t dst, uint32_t src, uint8_t rate, bool privateCall);
// 1.3.55: the radio's setup, c0 from draw() (spdr_call_setup_draw, at most SPDR_DRAW_MAX draws). RESERVED: as many
// reserved values in a row; NO_RANDOM: the generator refused. Either way nothing is set up ("SPDR Error").
spdrTxSetup_t spdr_tx_setup_draw(spdrTx_t *tx, const uint8_t *key, spdrDraw_t draw, void *ctx,
		uint32_t dst, uint32_t src, uint8_t rate, bool privateCall);

// The 9 LC bytes (voice LC header, embedded LC, terminator), the 10 PI header bytes, the 3 wake-up source bytes (R61).
static inline const uint8_t *spdr_tx_lc9(const spdrTx_t *tx) { return tx->call.lc9; }
static inline const uint8_t *spdr_tx_pi10(const spdrTx_t *tx) { return tx->pi10; }
static inline const uint8_t *spdr_tx_wake_src3(const spdrTx_t *tx) { return &tx->call.lc9[6]; }

// One Codec 2 frame: spdr_c2_bytes(rate) bytes. False (and counted as dropped) when the line has no room.
bool spdr_tx_push(spdrTx_t *tx, const uint8_t *c2);
// Frames in the line.
static inline uint8_t spdr_tx_queued(const spdrTx_t *tx) { return (uint8_t)(tx->qIn - tx->qOut); }

// burst = 0 (A) ... 5 (F). Burst A starts superframe l (its keystream and late-entry words); burst F ends it.
void spdr_tx_burst(spdrTx_t *tx, int burst, uint8_t out27[27]);

void spdr_tx_end(spdrTx_t *tx);

#endif
