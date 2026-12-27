/*
 * Sentinel6 SPDR stage 4: one SPDR call on the receive side, pure C (no radio parts).
 * Protocol: the SPDR protocol and its requirements guide.
 * Host tests: round trip with crypto/spdr_tx.c at every rate, late entry, noise,
 * lost frames, wrong key and destination, the leak test and its negative controls.
 *
 * The interrupt side (the HR-C6000's received-data interrupt) calls:
 *   spdr_rx_lc()      a CRC-valid LC with 00 53 40: the voice LC header (isHeader: a new call starts) or the embedded
 *                     LC (R65: held until the call's V0 is known).
 *   spdr_rx_pi()      a CRC-valid SPDR PI header (byte 1 = 53, 55 or 56: its mark): V0 and the encrypted flags.
 *   spdr_rx_burst()   the 27 voice bytes of burst A-F: error correction (protocol 4.1), the late-entry nibbles of places
 *                     45-48 (R52), and, once the call passed its checks, decryption at each frame's air place (R42).
 *   spdr_rx_end()     the terminator (R66): wipes the call.
 * The voice task takes the decrypted frames with spdr_rx_take() and builds Codec 2 frames with spdr_rx_assemble().
 *
 * Nothing leaves the receiver before the key check (R40) passed on this call's V0: no frame, no ID (R65). A call that
 * fails it, or carries a refused flags byte (R41), stays muted, with no message.
 *
 * 1.3.37 (quick re-keys and PTT chatter).
 * RX-A, RX-B, RX-C are proposed receiver rules, not yet numbered in the SPDR requirements guide; R65a changes:
 *   RX-A  the receiver keeps the LCs and PI headers of the reception (public bytes) and tries every pairing of a V0
 *        (PI header or late entry) with an LC; a failed pairing is not the end of the call (a stale chip page, which
 *        can hold the last call's LC on a new call's first reads, or a forged header no longer mutes a whole over).
 *   RX-B  each burst of a playing call is checked against the call's own clear late-entry bits for its superframe; a
 *        burst of another call is muted, two in a row drop the call (no garble when a terminator was missed).
 *   RX-C  a call accepted from its PI header after bursts were seen counts the superframes since that PI header.
 *   R65a while a call plays, a different header takes over only once its own pairing passes the key check.
 * 1.3.38 (review items M2-M8):
 *   RX-C now: a call from its PI header counts its superframes from that header's own time (burst A of superframe 0
 *        is 60 ms after it), kept per candidate; a forged PI header never moves a playing call's count.
 *   RX-D the reception's superframes are counted by time and letter together (a 60 ms grid): an interrupt late or
 *        early by up to 90 ms never moves a burst into another superframe; a burst off the grid is another call's.
 *   R54  late-entry pieces must have l values that follow on by the receiver's own count; a late-entry V0 whose LC
 *        comes later counts the superframes since.
 *   RX-B while playing, a burst that does not fit is muted, but the call is kept; it is dropped by R53 (two bad
 *        superframes: more than 14 of the 72 clear bits differ) or after 390 ms with nothing that fits.
 *   R66  a terminator ends only the call it belongs to (its LC). After a 390 ms end with no terminator, bursts on the
 *        call's timing within 2 s resume it (its public headers are paired and key-checked again).
 * 1.3.39 (review items M10-M14):
 *   M10  after a muted burst, a burst fits again (plays, and restarts the 390 ms of M7) only with at most 1 of its 12
 *        clear bits different; while bursts keep fitting the limit stays at most 2.
 *   M11  the resume of R66 looks at up to 6 bursts (one superframe) after the gap, not only the first burst heard: a
 *        burst with all 12 clear bits right resumes at once, else 2 with at most 1 different are needed.
 *   M12  a new grid (a burst off the old one) also forgets a late-entry V0 that waits for its LC: its l was counted
 *        on the old grid.
 *   M13  while playing, each burst that fits moves the grid by 1/8 of its offset (at most 4 ms): crystal drift over a
 *        long over stays inside the 90 ms window.
 *   M14  while playing, a burst may open a later superframe only if it fits the call's words for that superframe, and
 *        a burst that does not fit does not move the place in the superframe (a burst with a wrong letter, or one
 *        delivered late, no longer makes the true bursts after it be ignored as out of order).
 */
#ifndef SPDR_RX_H
#define SPDR_RX_H

#include <stdint.h>
#include <stdbool.h>
#include "crypto/spdr_core.h"
#include "crypto/spdr_voice.h"

#define SPDR_RXQ_FRAMES       64U   // decrypted frames waiting for the voice task (1.28 s); a power of 2
#define SPDR_RX_MAX_GROUPS    32U   // RX Group List entries the destination check reads
#define SPDR_RX_CANDS          3U   // 1.3.37 (RX-A): LCs and PI headers kept per reception (1.3.38: 3, was 2)
#define SPDR_RX_BURST_MISS     3U   // 1.3.37 (RX-B): a playing call's burst missing this many of its 12 clear bits is muted
#define SPDR_RX_SLIP_MS       90U   // 1.3.38 (RX-D): a burst further than this off the reception's 60 ms grid is another call's
#define SPDR_RX_LOST_MS      390U   // 1.3.38 (M7): a playing call with no burst that fits for this long is dropped (as R66)
#define SPDR_RX_RESUME_MS   5000U   // 1.3.38 (M2): after a 390 ms end without a terminator, bursts on the call's timing resume it.
                                     // 1.3.40: 5 s
#define SPDR_RX_SF_BAD_BITS   14U   // 1.3.38 (M7, R53 while playing): a superframe is bad when more of its 72 clear bits differ
#define SPDR_RX_REFIT_FITS     2U   // 1.3.40 (M16): after a muted burst, fitting bursts in a row needed before the call is heard again
#define SPDR_RX_BURST_REFIT    2U   // 1.3.39 (M10): after a muted burst, a burst missing this many of its 12 clear bits stays muted
#define SPDR_RX_RESUME_TRIES   6U   // 1.3.39 (M11): bursts looked at for a resume after the gap
#define SPDR_RX_RESUME_FITS    2U   // 1.3.39 (M11): of them, this many must fit
#define SPDR_RX_NUDGE_DIV      8    // 1.3.39 (M13): a fitting burst moves the grid by its offset / this
#define SPDR_RX_NUDGE_MAX_MS   4    // 1.3.39 (M13): and by at most this many ms

// What a queued frame is (R32): voice, or an erasure (its C0 failed: a pair may still use the copy; or the silence frame)
typedef enum { SPDR_RXF_VOICE = 0, SPDR_RXF_C0_LOST, SPDR_RXF_SILENCE } spdrRxFrameKind_t;

typedef struct
{
	uint8_t places[SPDR_PACKED_PLACES]; // places 0-48, 0-44 decrypted (spdr_places_pack form)
	uint8_t kind;                       // spdrRxFrameKind_t
	uint8_t frame;                      // 0-17, the frame's place in its superframe (pairs: 2k, 2k+1)
	uint8_t rate;                       // SPDR_RATE_2400 / 1600 / 1200, from the call's flags (R46)
	uint8_t call;                       // the call it belongs to (changes at every new call)
} spdrRxFrame_t;

typedef enum
{
	SPDR_RX_IDLE = 0,       // no call
	SPDR_RX_WAIT,           // a call: waiting for V0 (PI header or late entry) and the LC
	SPDR_RX_PLAY,           // the checks passed: frames go to the voice task
	SPDR_RX_REFUSED         // no pairing passed the key check or the flags (R40, R41): muted; a new LC, PI header or
	                        // late entry is looked at again (RX-A). With no key: muted until the next reception.
} spdrRxState_t;

typedef struct
{
	// Set by the radio for the channel (spdr_rx_channel)
	const uint8_t *key;                     // the channel's key in the key store (32 bytes), never copied; NULL: refuse
	uint32_t ownId;                         // the radio's own ID
	uint32_t contactId;                     // the channel's contact (24 bits)
	uint32_t groups[SPDR_RX_MAX_GROUPS];    // the channel's RX Group List (24 bits each)
	uint8_t numGroups;

	// The call
	volatile uint8_t state;                 // spdrRxState_t
	uint8_t callNo;                         // counts calls (spdrRxFrame_t.call)
	bool haveLc, haveV0, havePi, keyOk;
	bool refusedByFlags;                    // REFUSED by the flags byte (R41): a new LC does not reopen it
	uint8_t lc9[9];
	uint8_t pi10[10];
	uint8_t v0[8];
	uint8_t flagsEnc;
	spdrCall_t call;                        // c0, V0, E, LC (c0 and E are secrets: wiped at the end)
	uint8_t rate;
	uint32_t dst, src;                      // decrypted, valid once keyOk
	bool privateCall;

	// Superframes
	int8_t lastBurst;                       // the last burst seen (0-5), -1 none
	uint32_t lastBurstMs;                   // its time (the radio's ms clock)
	bool sfStarted;                         // a superframe is under way
	bool haveGrid;                          // 1.3.38 (RX-D): burst A of superframe s of this reception due at gridMs + 360 s
	uint32_t gridMs;
	int32_t sCur;                           // the grid's superframe being received (or the last one), -1 none
	int32_t lOff;                           // PLAY: l = s + lOff (mod 4096)
	uint32_t lastFitMs;                     // PLAY: the last burst that fitted the call (M7)
	uint16_t l;                             // the superframe being received (PLAY)
	bool ksValid;
	uint8_t ks[SPDR_KEYSTREAM_BYTES];
	uint32_t w24[SPDR_LE_WORDS];            // late-entry words being collected from the nibbles
	uint8_t burstMask;                      // bursts of this superframe seen (bit b)
	uint8_t badSf;                          // superframes in a row whose words were bad (R53)

	// Late entry (R53, R54)
	uint8_t pieces[3][3];
	uint8_t pieceMask;
	int32_t pieceOff;                       // M4: l - s of the pieces collected (they must agree)
	uint16_t joinL;                         // l of the superframe that completed V0

	// The line to the voice task
	spdrRxFrame_t q[SPDR_RXQ_FRAMES];
	volatile uint8_t qIn;                   // written by the interrupt side only
	volatile uint8_t qOut;                  // written by the voice task only

	// 1.3.37: candidates of the reception (public bytes only: LCs and PI headers as heard)
	uint8_t candLc[SPDR_RX_CANDS][9];
	uint8_t numLc;
	uint8_t candPi[SPDR_RX_CANDS][10];
	uint32_t candPiMs[SPDR_RX_CANDS];       // when burst A of each PI header's superframe 0 is due (RX-C, 1.3.38)
	uint8_t numPi;
	bool leHave;                            // a V0 by late entry waits for an LC that fits
	uint8_t leV0[8];
	uint8_t leFlags;
	uint16_t leJoinL;
	int32_t leOff;                          // M6: l = s + leOff for the late-entry V0
	uint32_t wantW24[SPDR_LE_WORDS];        // the playing call's late-entry words for superframe l (RX-B)
	uint8_t badBursts;                      // bursts in a row that missed them
	uint8_t refits;                         // 1.3.40 (M16): bursts in a row that fitted since the last muted one

	// Counts (tests, diagnostics)
	uint32_t framesVoice, framesC0Lost, framesSilence, framesDropped, refused, lateJoins, sfBad;
	uint32_t burstsMuted, dropped, takeovers, pairChecks;
	uint32_t burstsIgnored, regrids, termsIgnored, resumes;
	uint32_t opensRefused, gridNudges;      // 1.3.39: M14, M13
	uint32_t heldFits;                      // 1.3.40 (M16): fitting bursts kept silent after a muted one
	uint32_t resumeKeptByLoss;              // 1.3.40 (M17): resume records kept when the call timer ended a call
	bool haveBadV0;                         // 1.5.1: the last V0 whose flags byte was refused (rate, spare bits; public bytes)
	uint8_t badV0[8];
	uint32_t plays;                         // 1.3.39: calls that reached PLAY (the CALL card's redraw)

	// 1.3.38 (M2): the call that ended by the 390 ms end (public bytes and its timing only, never a secret)
	bool resHave;
	uint8_t resPi10[10];                    // its V0 and flags byte as a PI header (also for a call taken by late entry)
	uint8_t resLc9[9];
	uint32_t resAMs;                        // when burst A of its superframe 0 was due
	uint32_t resAtMs;                       // when it ended
	uint8_t resTries, resFits;              // 1.3.39 (M11): bursts looked at since the gap, and those that fitted
} spdrRx_t;

// The channel (key, own ID, contact, RX Group List). Called when the channel is tuned, before any call; also ends a call.
void spdr_rx_channel(spdrRx_t *rx, const uint8_t *key, uint32_t ownId, uint32_t contactId, const uint32_t *groups,
		int numGroups);

void spdr_rx_lc(spdrRx_t *rx, const uint8_t lc9[9], bool isHeader);
// ms: the radio's ms clock when the block was received (1.3.38: the superframe count is by time, RX-C, RX-D)
void spdr_rx_pi(spdrRx_t *rx, const uint8_t in10[10], uint32_t ms);
// burst = 0 (A) ... 5 (F). Superframes lost whole still count in l (R42): the letter and the time give the superframe.
void spdr_rx_burst(spdrRx_t *rx, int burst, const uint8_t in27[27], uint32_t ms);
// M8: the terminator's LC; true when it ends the reception (the playing call's own LC, see spdr_rx.c)
bool spdr_rx_terminator(spdrRx_t *rx, const uint8_t lc9[9]);
// R66: nothing of the call for 390 ms (no terminator). As spdr_rx_end(); 1.3.38 (M2): a playing call's public headers
// and timing are kept for SPDR_RX_RESUME_MS, and bursts on its timing resume it after the key check again.
void spdr_rx_timeout(spdrRx_t *rx, uint32_t ms);
void spdr_rx_end(spdrRx_t *rx);

static inline bool spdr_rx_playing(const spdrRx_t *rx) { return (rx->state == SPDR_RX_PLAY); }
// The decrypted IDs of the call being played (false while not playing)
bool spdr_rx_ids(const spdrRx_t *rx, uint32_t *dst, uint32_t *src, bool *privateCall);
// 1.5.1: the call that starts with this V0 was refused by its flags byte (an unknown rate, a spare bit)
bool spdr_rx_refused_v0(const spdrRx_t *rx, const uint8_t v0[8]);
void spdr_rx_wipe(void *p, size_t n); // 1.3.40: zeroes n bytes; never removed by the compiler
// 1.3.63: R40 for the position packet's decrypted destination (the channel's contact, RX Group List or own ID)
bool spdr_rx_destination_ok(const spdrRx_t *rx, uint32_t dst);

// The voice task: the next decrypted frame; false when none is waiting
bool spdr_rx_take(spdrRx_t *rx, spdrRxFrame_t *out);

/*
 * The voice task's assembler: frames -> Codec 2 frames (R27, R32, R33). One Codec 2 frame (2400) or pair (1600, 1200)
 * at a time. spdr_rx_assemble() takes one frame and says whether a Codec 2 frame is complete:
 *   SPDR_ASM_NONE      nothing to decode yet (the first frame of a pair)
 *   SPDR_ASM_PLAY      c2 holds the bits; decode and play at gain 1
 *   SPDR_ASM_REPEAT    an erasure: c2 holds the last good bits again; decode and play at gainQ8 / 256 (lowered energy)
 *   SPDR_ASM_MUTE      an erasure after 3 in a row, or before any good frame: play silence, do not decode
 * A pair that loses a frame (the frame numbers do not follow) is an erasure. A new call restarts the assembler.
 */
#define SPDR_ASM_REPEATS      3U
typedef enum { SPDR_ASM_NONE = 0, SPDR_ASM_PLAY, SPDR_ASM_REPEAT, SPDR_ASM_MUTE } spdrAsm_t;

typedef struct
{
	uint8_t call;
	bool started;
	uint8_t rate;
	bool haveF1;
	uint8_t f1Frame;
	uint8_t f1Kind;
	uint8_t f1[SPDR_PLACES];
	uint8_t last[SPDR_C2_BYTES_1600];
	bool haveLast;
	uint8_t erasures;                       // in a row
	int8_t lastFrame;                       // the last frame number taken (0-17), -1 none
} spdrRxAsm_t;

void spdr_rx_asm_reset(spdrRxAsm_t *a);
spdrAsm_t spdr_rx_assemble(spdrRxAsm_t *a, const spdrRxFrame_t *f, uint8_t c2[SPDR_C2_BYTES_1600], uint16_t *gainQ8);
// A Codec 2 frame that never came (the bursts stopped): counted as an erasure
spdrAsm_t spdr_rx_assemble_lost(spdrRxAsm_t *a, uint8_t c2[SPDR_C2_BYTES_1600], uint16_t *gainQ8);
// Before spdr_rx_assemble(): the whole Codec 2 frames lost between the last frame taken and f (bursts that never came),
// each to be played as spdr_rx_assemble_lost(). Gaps of a superframe or more count from frame numbers only.
int spdr_rx_missing(const spdrRxAsm_t *a, const spdrRxFrame_t *f);

#endif
