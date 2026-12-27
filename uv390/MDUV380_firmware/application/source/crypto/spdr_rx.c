/*
 * Sentinel6 SPDR stage 4: the receive side, pure C. See include/crypto/spdr_rx.h.
 */
#if defined(ENABLE_SPDR)

#include <string.h>
#include "crypto/spdr_rx.h"
#include "ambeFec.h" /* RadioFoundry, MIT: source/radiofoundry */

// Negative controls of the host test, never on the radio: NO_DST plays any destination (R40 off),
// EARLY passes frames on before the key check (R65 off), KEEP leaves the keystream after the call (the leak test).
// The test must fail with each.
// 1.3.37, the chatter host test: REFUSE mutes the whole call after one failed pairing (RX-A off), BURSTS
// plays every
// burst (RX-B off), TAKEOVER lets any different header end a playing call (R65a as in 1.3.36), L0 starts a call taken from
// its PI header at superframe 0 whenever it is taken (RX-C off).
// 1.3.38: SLIP counts superframes from the gap rounded to bursts (M5 off), ANCHOR takes the first burst heard as
// superframe 0 of a call taken from its PI header (M2 off), LE starts a late-entry call at the superframe after the one
// that completed V0 (M6 off), PIECES joins late-entry pieces whatever their l (M4 off), DROP2 drops a call after two
// bad bursts and counts a superframe bad by its decoded words (M7 off), TERM ends any call at any terminator (M8 off),
// RESUME forgets a call at the 390 ms end (M2's resume off), PIPLAY lets a PI header during play restart the count.
// 1.3.39: M10 keeps the limit of 2 after a muted burst, M11 tries the resume on the first burst only, M12 keeps a
// late-entry V0 over a new grid, M13 never moves the grid, M14 lets any burst open a later superframe.
// 1.3.40: M15 does not count a refused opening as a bad burst, M16 gives sound again with the first fitting burst,
// M17 keeps no resume record when the call timer ends a call, M19 leaves a refused burst's bits and place,
// RESUME2S keeps 1.3.39's 2 s resume window.
#if defined(SPDR_RX_NEG_NO_DST) || defined(SPDR_RX_NEG_EARLY) || defined(SPDR_RX_NEG_KEEP) || \
		defined(SPDR_RX_NEG_REFUSE) || defined(SPDR_RX_NEG_BURSTS) || defined(SPDR_RX_NEG_TAKEOVER) || defined(SPDR_RX_NEG_L0) || \
		defined(SPDR_RX_NEG_SLIP) || defined(SPDR_RX_NEG_ANCHOR) || defined(SPDR_RX_NEG_LE) || defined(SPDR_RX_NEG_PIECES) || \
		defined(SPDR_RX_NEG_DROP2) || defined(SPDR_RX_NEG_TERM) || defined(SPDR_RX_NEG_RESUME) || defined(SPDR_RX_NEG_PIPLAY) || \
		defined(SPDR_RX_NEG_M10) || defined(SPDR_RX_NEG_M11) || defined(SPDR_RX_NEG_M12) || defined(SPDR_RX_NEG_M13) || \
		defined(SPDR_RX_NEG_M14) || defined(SPDR_RX_NEG_M15) || defined(SPDR_RX_NEG_M16) || defined(SPDR_RX_NEG_M17) || \
		defined(SPDR_RX_NEG_M19) || defined(SPDR_RX_NEG_RESUME2S)
#if defined(__arm__)
#error SPDR_RX_NEG_* are for the host test only
#endif
#endif

#if defined(SPDR_RX_NEG_REFUSE)
#define NEG_REFUSE 1
#else
#define NEG_REFUSE 0
#endif
#if defined(SPDR_RX_NEG_BURSTS)
#define NEG_BURSTS 1
#else
#define NEG_BURSTS 0
#endif
#if defined(SPDR_RX_NEG_TAKEOVER)
#define NEG_TAKEOVER 1
#else
#define NEG_TAKEOVER 0
#endif
#if defined(SPDR_RX_NEG_L0)
#define NEG_L0 1
#else
#define NEG_L0 0
#endif
#if defined(SPDR_RX_NEG_SLIP)
#define NEG_SLIP 1
#else
#define NEG_SLIP 0
#endif
#if defined(SPDR_RX_NEG_ANCHOR)
#define NEG_ANCHOR 1
#else
#define NEG_ANCHOR 0
#endif
#if defined(SPDR_RX_NEG_LE)
#define NEG_LE 1
#else
#define NEG_LE 0
#endif
#if defined(SPDR_RX_NEG_PIECES)
#define NEG_PIECES 1
#else
#define NEG_PIECES 0
#endif
#if defined(SPDR_RX_NEG_DROP2)
#define NEG_DROP2 1
#else
#define NEG_DROP2 0
#endif
#if defined(SPDR_RX_NEG_PIPLAY)
#define NEG_PIPLAY 1
#else
#define NEG_PIPLAY 0
#endif
#if defined(SPDR_RX_NEG_RESUME)
#define NEG_RESUME 1
#else
#define NEG_RESUME 0
#endif
#if defined(SPDR_RX_NEG_TERM)
#define NEG_TERM 1
#else
#define NEG_TERM 0
#endif
#if defined(SPDR_RX_NEG_M10)
#define NEG_M10 1
#else
#define NEG_M10 0
#endif
#if defined(SPDR_RX_NEG_M11)
#define NEG_M11 1
#else
#define NEG_M11 0
#endif
#if defined(SPDR_RX_NEG_M12)
#define NEG_M12 1
#else
#define NEG_M12 0
#endif
#if defined(SPDR_RX_NEG_M13)
#define NEG_M13 1
#else
#define NEG_M13 0
#endif
#if defined(SPDR_RX_NEG_M14)
#define NEG_M14 1
#else
#define NEG_M14 0
#endif

#if defined(SPDR_RX_NEG_M15)
#define NEG_M15 1
#else
#define NEG_M15 0
#endif
#if defined(SPDR_RX_NEG_M16)
#define NEG_M16 1
#else
#define NEG_M16 0
#endif
#if defined(SPDR_RX_NEG_M17)
#define NEG_M17 1
#else
#define NEG_M17 0
#endif
#if defined(SPDR_RX_NEG_RETIME)
#define NEG_RETIME 1
#else
#define NEG_RETIME 0
#endif
#if defined(SPDR_RX_NEG_RESUME2S)
#define RESUME_MS 2000U
#else
#define RESUME_MS SPDR_RX_RESUME_MS
#endif
#if defined(SPDR_RX_NEG_M19)
#define NEG_M19 1
#else
#define NEG_M19 0
#endif

static void wipe(void *p, size_t n)
{
	volatile uint8_t *b = (volatile uint8_t *)p;
	while (n--)
	{
		*b++ = 0;
	}
}

// 1.3.40 (M18): the same wipe for the CALL card's texts (its volatile stores are not removed by the compiler)
void spdr_rx_wipe(void *p, size_t n)
{
	wipe(p, n);
}

static void clearSecrets(spdrRx_t *rx)
{
	spdr_call_clear(&rx->call);
#if !defined(SPDR_RX_NEG_KEEP)
	wipe(rx->ks, sizeof(rx->ks));
#endif
	rx->ksValid = false;
	rx->keyOk = false;
	rx->dst = 0;
	rx->src = 0;
}

static void restartCollection(spdrRx_t *rx)
{
	rx->pieceMask = 0;
	wipe(rx->pieces, sizeof(rx->pieces));
}

// 1.3.37: small lists of public bytes (LCs, PI headers), newest first
static bool inList(const uint8_t *list, unsigned n, unsigned size, const uint8_t *b, unsigned cmp)
{
	for (unsigned i = 0; i < n; i++)
	{
		if (memcmp(list + (i * size), b, cmp) == 0)
		{
			return true;
		}
	}
	return false;
}

static void addList(uint8_t *list, uint8_t *n, unsigned size, const uint8_t *b)
{
	memmove(list + size, list, size * (SPDR_RX_CANDS - 1U));
	memcpy(list, b, size);
	if (*n < SPDR_RX_CANDS)
	{
		(*n)++;
	}
}

static void removeAt(uint8_t *list, uint8_t *n, unsigned size, unsigned i)
{
	if (i + 1U < *n)
	{
		memmove(list + (i * size), list + ((i + 1U) * size), size * (*n - i - 1U));
	}
	(*n)--;
	memset(list + (*n * size), 0, size);
}

// 1.3.38: the reception's superframe grid in time (RX-D). Bursts come every 60 ms; burst A of superframe s at
// gridMs + 360 s. The letter and the time together give s, so a late or early interrupt (up to SPDR_RX_SLIP_MS) never
// moves a burst into another superframe (M5), and a PI header gives its call's superframe 0 by its own time (M2).
static int32_t roundDiv(int32_t x, int32_t d)
{
	return (x >= 0) ? ((x + (d / 2)) / d) : -(((-x) + (d / 2)) / d);
}

static uint16_t mod4096(int32_t x)
{
	return (uint16_t)(((x % 4096) + 4096) % 4096);
}

static void forgetCandidates(spdrRx_t *rx)
{
	rx->numLc = 0;
	rx->numPi = 0;
	memset(rx->candLc, 0, sizeof(rx->candLc));
	memset(rx->candPi, 0, sizeof(rx->candPi));
	memset(rx->candPiMs, 0, sizeof(rx->candPiMs));
	rx->leHave = false;
	wipe(rx->leV0, sizeof(rx->leV0));
}

static void forgetGrid(spdrRx_t *rx)
{
	rx->haveGrid = false;
	rx->sfStarted = false;
	rx->lastBurst = -1;
	rx->sCur = -1;
	rx->burstMask = 0;
	memset(rx->w24, 0, sizeof(rx->w24));
	restartCollection(rx);
	if (NEG_M12 == 0)
	{
		// M12: a late-entry V0 waiting for its LC counted its l on this grid (leOff): it goes with it
		rx->leHave = false;
		wipe(rx->leV0, sizeof(rx->leV0));
		rx->leOff = 0;
	}
}

static void newCall(spdrRx_t *rx)
{
	clearSecrets(rx);
	forgetCandidates(rx);
	forgetGrid(rx);
	rx->state = SPDR_RX_WAIT;
	rx->callNo++;
	rx->haveLc = false;
	rx->haveV0 = false;
	rx->havePi = false;
	rx->refusedByFlags = false;
	rx->rate = SPDR_RATE_2400;
	rx->privateCall = false;
	rx->l = 0;
	rx->lOff = 0;
	rx->badSf = 0;
	rx->badBursts = 0;
	rx->refits = 0;
}

static void endCall(spdrRx_t *rx)
{
	clearSecrets(rx);
	forgetCandidates(rx);
	forgetGrid(rx);
	rx->state = SPDR_RX_IDLE;
	rx->haveLc = false;
	rx->haveV0 = false;
	rx->havePi = false;
}

static void forgetResume(spdrRx_t *rx)
{
	rx->resHave = false;
	rx->resTries = 0;
	rx->resFits = 0;
	memset(rx->resPi10, 0, sizeof(rx->resPi10));
	memset(rx->resLc9, 0, sizeof(rx->resLc9));
}

void spdr_rx_end(spdrRx_t *rx)
{
	endCall(rx);
	forgetResume(rx);
}

static void dropCall(spdrRx_t *rx);

// M2: the playing call's public headers and timing, for a resume within SPDR_RX_RESUME_MS
static bool keepForResume(spdrRx_t *rx, uint32_t ms)
{
	if ((rx->state != SPDR_RX_PLAY) || (rx->haveGrid == false) || NEG_RESUME)
	{
		return false;
	}
	rx->resPi10[0] = rx->flagsEnc;
	rx->resPi10[1] = SPDR_FID;
	memcpy(&rx->resPi10[2], rx->v0, 8);
	memcpy(rx->resLc9, rx->lc9, 9);
	rx->resAMs = rx->gridMs - (uint32_t)(360 * rx->lOff); // l = 0
	rx->resAtMs = ms;
	rx->resTries = 0;
	rx->resFits = 0;
	rx->resHave = true;
	return true;
}

// M17 (1.3.40): the call timer ended the playing call (bursts heard, none fitting for SPDR_RX_LOST_MS: a fade at the
// edge of range): it may resume as after the reception's 390 ms end. Not for an R53 drop.
static void dropCallLost(spdrRx_t *rx, uint32_t ms)
{
	if ((NEG_M17 == 0) && keepForResume(rx, ms))
	{
		rx->resumeKeptByLoss++;
	}
	dropCall(rx);
}

void spdr_rx_timeout(spdrRx_t *rx, uint32_t ms)
{
	bool had = (rx->resHave && (NEG_M17 == 0)); // M17: kept when the call timer ended the call before
	bool keep = keepForResume(rx, ms);
	endCall(rx);
	if ((keep == false) && (had == false))
	{
		forgetResume(rx);
	}
	rx->resHave = (keep || had);
}

void spdr_rx_channel(spdrRx_t *rx, const uint8_t *key, uint32_t ownId, uint32_t contactId, const uint32_t *groups,
		int numGroups)
{
	bool same = (rx->resHave && (key == rx->key) && ((ownId & 0xFFFFFFU) == rx->ownId) && ((contactId & 0xFFFFFFU) == rx->contactId));
	endCall(rx); // a reception starts again on the same channel: a call that timed out may resume (M2)
	if (same == false)
	{
		forgetResume(rx);
	}
	rx->key = key;
	rx->ownId = ownId & 0xFFFFFFU;
	rx->contactId = contactId & 0xFFFFFFU;
	rx->numGroups = 0;
	for (int i = 0; (groups != NULL) && (i < numGroups) && (i < (int)SPDR_RX_MAX_GROUPS); i++)
	{
		rx->groups[rx->numGroups++] = groups[i] & 0xFFFFFFU;
	}
}

// R40: the decrypted destination is the channel's contact, a group of its RX Group List, or the radio's own ID
static bool destinationOk(const spdrRx_t *rx, uint32_t dst)
{
#if defined(SPDR_RX_NEG_NO_DST)
	return true;
#endif
	if ((dst == rx->ownId) || (dst == rx->contactId))
	{
		return true;
	}
	for (unsigned i = 0; i < rx->numGroups; i++)
	{
		if (rx->groups[i] == dst)
		{
			return true;
		}
	}
	return false;
}

bool spdr_rx_destination_ok(const spdrRx_t *rx, uint32_t dst)
{
	return destinationOk(rx, dst & 0xFFFFFFU);
}

// R40, R41 for one pairing of a V0 with an LC: the flags byte and the destination. The secrets are wiped again here.
static bool pairCheck(spdrRx_t *rx, const uint8_t v0[8], uint8_t flagsEnc, const uint8_t lc9[9])
{
	uint8_t c0[8], e[16], rate;
	bool priv, emerg, ok;
	uint32_t dst, src;

	rx->pairChecks++;
	spdr_p_inverse(rx->key, v0, c0);
	spdr_lc_block(rx->key, c0, e);
	ok = spdr_flags_read((uint8_t)(flagsEnc ^ e[6]), &rate, &priv, &emerg);
	if (ok == false)
	{
		memcpy(rx->badV0, v0, 8); // 1.5.1: its position packet is not shown either
		rx->haveBadV0 = true;
	}
	ok = (ok && spdr_lc_open(e, lc9, &dst, &src) && destinationOk(rx, dst));
	wipe(c0, sizeof(c0));
	wipe(e, sizeof(e));
	return ok;
}

// RX-B: the late-entry words superframe l of the playing call carries (public: V0, the flags byte and l are on the air)
static void expectWords(spdrRx_t *rx)
{
	uint16_t w12[SPDR_LE_WORDS];

	spdr_le_words(rx->v0, rx->flagsEnc, rx->l, w12);
	for (unsigned j = 0; j < SPDR_LE_WORDS; j++)
	{
		rx->wantW24[j] = spdr_golay24(w12[j]);
	}
}

// The pairing passed (R40, R65): the call plays. pi10 NULL: V0 came by late entry, l = s + leOff; else from that PI
// header, whose burst A of superframe 0 was due at piAMs (RX-C, 1.3.38: by the header's own time, M2).
static void play(spdrRx_t *rx, const uint8_t v0[8], uint8_t flagsEnc, const uint8_t *pi10, uint32_t piAMs, int32_t leOff,
		const uint8_t lc9[9])
{
	uint8_t rate;
	bool priv, emerg;

	spdr_p_inverse(rx->key, v0, rx->call.c0);
	memcpy(rx->call.v0, v0, 8);
	spdr_lc_block(rx->key, rx->call.c0, rx->call.e);
	(void)spdr_flags_read((uint8_t)(flagsEnc ^ rx->call.e[6]), &rate, &priv, &emerg); // checked by pairCheck
	(void)emerg; // R47: the hidden emergency flag is ignored on receive until E1 is decided
	(void)spdr_lc_open(rx->call.e, lc9, &rx->dst, &rx->src); // R44: no caller check
	memcpy(rx->call.lc9, lc9, 9);
	memcpy(rx->v0, v0, 8);
	rx->flagsEnc = flagsEnc;
	memcpy(rx->lc9, lc9, 9);
	rx->haveLc = true;
	rx->haveV0 = true;
	rx->havePi = (pi10 != NULL);
	rx->rate = rate;
	rx->privateCall = priv;
	rx->keyOk = true;
	rx->state = SPDR_RX_PLAY;
	rx->plays++;
	rx->badSf = 0;
	rx->badBursts = 0;
	rx->refits = 0;
	restartCollection(rx);

	if (pi10 == NULL)
	{
		// M6: the superframes since the one that completed V0 count, also when the LC came later
		rx->lOff = (NEG_LE ? ((int32_t)rx->leJoinL - rx->sCur) : leOff);
	}
	else
	{
		memcpy(rx->pi10, pi10, 10);
		if (NEG_ANCHOR && (rx->haveGrid == false))
		{
			rx->lOff = 0; // 1.3.37: the first burst heard was taken as superframe 0
		}
		else
		{
			// The grid of this call: from its PI header (a pairing that passed: a forged one never gets here)
			if (rx->lastBurst >= 0)
			{
				rx->sCur = roundDiv((int32_t)(rx->lastBurstMs - (60U * (uint32_t)rx->lastBurst) - piAMs), 360);
				rx->sfStarted = (rx->sfStarted && (rx->sCur >= 0));
			}
			rx->gridMs = piAMs;
			rx->haveGrid = true;
			rx->lOff = 0;
			if (NEG_L0 && (rx->lastBurst >= 0))
			{
				rx->lOff = -(rx->sCur + 1); // 1.3.36: superframe 0 from the next one on, whenever the call is taken
				rx->sfStarted = false;
			}
		}
	}
	rx->lastFitMs = ((rx->lastBurst >= 0) ? rx->lastBurstMs : piAMs);
	if (rx->sfStarted && (rx->lastBurst < 5))
	{
		// the check passed inside a superframe: the rest of it plays at its own number
		rx->l = mod4096(rx->sCur + rx->lOff);
		spdr_voice_keystream(rx->key, rx->call.c0, rx->l, rx->ks);
		rx->ksValid = true;
		expectWords(rx);
	}
	else
	{
		rx->ksValid = false;
	}
}

static void addPi(spdrRx_t *rx, const uint8_t pi10[10], uint32_t aMs)
{
	memmove(&rx->candPiMs[1], &rx->candPiMs[0], sizeof(rx->candPiMs[0]) * (SPDR_RX_CANDS - 1U));
	rx->candPiMs[0] = aMs;
	addList(&rx->candPi[0][0], &rx->numPi, 10U, pi10);
}

static void removePi(spdrRx_t *rx, unsigned i)
{
	removeAt(&rx->candPi[0][0], &rx->numPi, 10U, i);
	for (unsigned k = i; k + 1U < SPDR_RX_CANDS; k++)
	{
		rx->candPiMs[k] = rx->candPiMs[k + 1U];
	}
	rx->candPiMs[SPDR_RX_CANDS - 1U] = 0;
}

// RX-A: every pairing of the reception's PI headers (and the late-entry V0) with its LCs is tried; one that passes
// plays. None passing is REFUSED (muted, no message), which a new LC, PI header or late entry looks at again.
static void tryAll(spdrRx_t *rx)
{
	if (rx->key == NULL)
	{
		clearSecrets(rx);
		rx->state = SPDR_RX_REFUSED;
		rx->refusedByFlags = true; // no key: nothing can pass until the next reception
		rx->refused++;
		return;
	}
	if (rx->numLc == 0U)
	{
		return;
	}
	for (unsigned i = 0; i < rx->numPi; i++)
	{
		for (unsigned j = 0; j < rx->numLc; j++)
		{
			if (pairCheck(rx, &rx->candPi[i][2], rx->candPi[i][0], rx->candLc[j]))
			{
				uint8_t pi[10], lc[9];
				memcpy(pi, rx->candPi[i], 10);
				memcpy(lc, rx->candLc[j], 9);
				play(rx, &pi[2], pi[0], pi, rx->candPiMs[i], 0, lc);
				return;
			}
		}
	}
	if (rx->leHave)
	{
		for (unsigned j = 0; j < rx->numLc; j++)
		{
			if (pairCheck(rx, rx->leV0, rx->leFlags, rx->candLc[j]))
			{
				uint8_t lc[9];
				memcpy(lc, rx->candLc[j], 9);
				play(rx, rx->leV0, rx->leFlags, NULL, 0, rx->leOff, lc);
				return;
			}
		}
	}
	if ((rx->numPi > 0U) || rx->leHave)
	{
		if (rx->state != SPDR_RX_REFUSED)
		{
			rx->refused++;
		}
		rx->state = SPDR_RX_REFUSED; // R40, R41: a wrong key, destination or flags byte: muted, no message
		rx->refusedByFlags = NEG_REFUSE;
	}
}

// R53, RX-B: the playing call does not fit what is heard any more: muted; its PI header and LC leave the candidates
// (late entry finds the call again if it was this one after all), the other candidates stay
static void dropCall(spdrRx_t *rx)
{
	for (unsigned i = 0; i < rx->numPi; i++)
	{
		if (rx->havePi && (memcmp(rx->candPi[i], rx->pi10, 10) == 0))
		{
			removePi(rx, i);
			break;
		}
	}
	for (unsigned i = 0; i < rx->numLc; i++)
	{
		if (memcmp(rx->candLc[i], rx->lc9, 9) == 0)
		{
			removeAt(&rx->candLc[0][0], &rx->numLc, 9U, i);
			break;
		}
	}
	clearSecrets(rx);
	rx->state = SPDR_RX_WAIT;
	rx->haveLc = false;
	rx->haveV0 = false;
	rx->havePi = false;
	rx->leHave = false;
	rx->badSf = 0;
	rx->badBursts = 0;
	rx->refits = 0;
	rx->dropped++;
	restartCollection(rx);
}

// R65a (1.3.37, changed; s6-spdr to agree): while a call plays, a different voice LC header or PI header takes over
// only when a pairing of the new headers passes the key check itself; until then the call goes on (a forged header
// cannot stop it, nor move its superframe count: the grid changes only for a pairing that passed)
static void takeover(spdrRx_t *rx)
{
	for (unsigned i = 0; i < rx->numPi; i++)
	{
		for (unsigned j = 0; j < rx->numLc; j++)
		{
			bool mine = ((rx->havePi && (memcmp(rx->candPi[i], rx->pi10, 10) == 0)) || (memcmp(rx->candLc[j], rx->lc9, 9) == 0));
			if ((mine == false) && pairCheck(rx, &rx->candPi[i][2], rx->candPi[i][0], rx->candLc[j]))
			{
				uint8_t pi[10], lc[9];
				uint32_t aMs = rx->candPiMs[i];
				int8_t lastBurst = rx->lastBurst;
				memcpy(pi, rx->candPi[i], 10);
				memcpy(lc, rx->candLc[j], 9);
				newCall(rx);
				rx->lastBurst = lastBurst; // the time of the last burst stays (lastBurstMs): the new call's grid
				addPi(rx, pi, aMs);
				addList(&rx->candLc[0][0], &rx->numLc, 9U, lc);
				rx->takeovers++;
				tryAll(rx);
				return;
			}
		}
	}
}

static bool lcIsSpdr(const uint8_t lc9[9])
{
	return ((lc9[0] == SPDR_LC_BYTE0) && (lc9[1] == SPDR_FID) && (lc9[2] == SPDR_LC_BYTE2));
}

void spdr_rx_lc(spdrRx_t *rx, const uint8_t lc9[9], bool isHeader)
{
	if (lcIsSpdr(lc9) == false)
	{
		return;
	}
	if ((rx->state == SPDR_RX_REFUSED) && rx->refusedByFlags)
	{
		return; // no key
	}
	if (rx->state == SPDR_RX_IDLE)
	{
		newCall(rx); // a voice LC header starts a call; an embedded LC: joined late
	}
	else if (rx->state == SPDR_RX_PLAY)
	{
		if ((memcmp(rx->lc9, lc9, 9) == 0) || (isHeader == false))
		{
			return; // the call's own LC, or the chip's stale page while playing (R65)
		}
		if (NEG_TAKEOVER)
		{
			newCall(rx);
			addList(&rx->candLc[0][0], &rx->numLc, 9U, lc9);
			return;
		}
		if (inList(&rx->candLc[0][0], rx->numLc, 9U, lc9, 9U) == false)
		{
			addList(&rx->candLc[0][0], &rx->numLc, 9U, lc9);
		}
		takeover(rx);
		return;
	}
	else if (inList(&rx->candLc[0][0], rx->numLc, 9U, lc9, 9U))
	{
		return; // R64: one or more identical LCs
	}
	addList(&rx->candLc[0][0], &rx->numLc, 9U, lc9);
	tryAll(rx);
}

// 1.5.2 (protocol 6.4): the same PI header again before the first voice burst: the latest one sets the time. It moves
// only the time of its own candidate, and of the playing call when it is that call's own.
static void retimePi(spdrRx_t *rx, const uint8_t pi10[10], uint32_t aMs)
{
	if (rx->lastBurst >= 0)
	{
		return;
	}
	for (unsigned i = 0; i < rx->numPi; i++)
	{
		if (memcmp(rx->candPi[i], pi10, 10) == 0)
		{
			rx->candPiMs[i] = aMs;
		}
	}
	if ((rx->state == SPDR_RX_PLAY) && rx->havePi && (memcmp(rx->pi10, pi10, 10) == 0))
	{
		rx->gridMs = aMs;
		rx->lastFitMs = aMs;
	}
}

void spdr_rx_pi(spdrRx_t *rx, const uint8_t in10[10], uint32_t ms)
{
	uint8_t pi10[10]; // V0 is used from the candidate list (a stale or forged block is a pairing that fails)
	uint32_t toVoiceMs = spdr_pi_unmark(in10, pi10);

	if (toVoiceMs == 0U)
	{
		return;
	}
	if ((rx->state == SPDR_RX_REFUSED) && rx->refusedByFlags)
	{
		return;
	}
	if ((rx->state == SPDR_RX_IDLE) || (NEG_TAKEOVER && (rx->state == SPDR_RX_PLAY) &&
			(inList(&rx->candPi[0][0], rx->numPi, 10U, pi10, 10U) == false)))
	{
		newCall(rx); // the voice LC header was missed
	}
	if (inList(&rx->candPi[0][0], rx->numPi, 10U, pi10, 10U))
	{
		if (NEG_RETIME == 0)
		{
			retimePi(rx, pi10, ms + toVoiceMs);
		}
		return; // the same PI header again (or the chip's stale page)
	}
	addPi(rx, pi10, ms + toVoiceMs); // RX-C: burst A of this call's superframe 0 comes that long after its PI header
	if (NEG_PIPLAY && (rx->state == SPDR_RX_PLAY))
	{
		rx->gridMs = ms + toVoiceMs; // 1.3.37-like: any PI header restarts the playing call's count
		rx->lOff = 0;
		rx->sfStarted = false;
		rx->lastBurst = -1;
	}
	if (rx->state == SPDR_RX_PLAY)
	{
		takeover(rx);
		return;
	}
	tryAll(rx);
}

// M8: a terminator ends the call it belongs to only: the playing call's own LC; while waiting, one of the reception's
// LCs (or any, when none came yet). Another call's terminator on the channel is ignored (the 390 ms end covers a real
// end whose terminator was lost). True: the reception ended.
bool spdr_rx_terminator(spdrRx_t *rx, const uint8_t lc9[9])
{
	bool end;

	if (NEG_TERM || (rx->state == SPDR_RX_IDLE))
	{
		end = true;
	}
	else if (rx->state == SPDR_RX_PLAY)
	{
		end = (memcmp(rx->lc9, lc9, 9) == 0);
	}
	else
	{
		end = ((rx->numLc == 0U) || inList(&rx->candLc[0][0], rx->numLc, 9U, lc9, 9U));
	}
	if (end)
	{
		spdr_rx_end(rx);
	}
	else
	{
		rx->termsIgnored++;
	}
	return end;
}

static void push(spdrRx_t *rx, const uint8_t p49[SPDR_PLACES], uint8_t kind, uint8_t frame)
{
	if ((uint8_t)(rx->qIn - rx->qOut) >= SPDR_RXQ_FRAMES)
	{
		rx->framesDropped++;
		return;
	}
	spdrRxFrame_t *e = &rx->q[rx->qIn % SPDR_RXQ_FRAMES];
	spdr_places_pack(p49, e->places);
	e->kind = kind;
	e->frame = frame;
	e->rate = rx->rate;
	e->call = rx->callNo;
	__asm__ volatile("" ::: "memory"); // the entry is written before the hrc6000Task sees it
	rx->qIn++;
	if (kind == SPDR_RXF_VOICE)
	{
		rx->framesVoice++;
	}
	else if (kind == SPDR_RXF_C0_LOST)
	{
		rx->framesC0Lost++;
	}
	else
	{
		rx->framesSilence++;
	}
}

// The end of a superframe: its three late-entry words (R52, R53, R54)
static void finishSuperframe(spdrRx_t *rx, bool complete)
{
	uint16_t d[SPDR_LE_WORDS];
	bool allOk = complete;

	for (unsigned j = 0; j < SPDR_LE_WORDS; j++)
	{
		int e = ambeGolay24Decode(rx->w24[j], &d[j]);
		if ((e < 0) || (e > 2))
		{
			allOk = false; // R53: a word that needed 3 corrections is not used
		}
	}

	if ((rx->state == SPDR_RX_PLAY) && (complete == false))
	{
		// bursts were lost: the words cannot be checked; neither good nor bad (lost bursts are not a wrong key or l)
	}
	else if (rx->state == SPDR_RX_PLAY)
	{
		bool bad;
		if (NEG_DROP2)
		{
			uint16_t want[SPDR_LE_WORDS];
			spdr_le_words(rx->v0, rx->flagsEnc, rx->l, want);
			bad = ((allOk == false) || (memcmp(d, want, sizeof(d)) != 0)); // 1.3.37: a word with 3 errors is bad
		}
		else
		{
			// M7: bad = more than SPDR_RX_SF_BAD_BITS of the 72 clear bits differ from the call's own words (bit
			// errors that still give usable speech stay under it; another call or another l is far over it)
			unsigned dist = 0;
			for (unsigned j = 0; j < SPDR_LE_WORDS; j++)
			{
				dist += (unsigned)__builtin_popcount(rx->w24[j] ^ rx->wantW24[j]);
			}
			bad = (dist > SPDR_RX_SF_BAD_BITS);
		}
		if (bad == false)
		{
			rx->badSf = 0;
		}
		else
		{
			rx->sfBad++;
			if (++rx->badSf >= 2)
			{
				dropCall(rx); // R53: two bad superframes in a row: mute and collect V0 again
			}
		}
	}
	else if ((rx->state == SPDR_RX_WAIT) || ((rx->state == SPDR_RX_REFUSED) && (rx->refusedByFlags == false)))
	{
		if (allOk == false)
		{
			return; // R53: a superframe with a dropped word gives nothing
		}
		uint16_t l12 = d[0];
		unsigned k = l12 % 3U;
		uint32_t p24 = (((uint32_t)d[1]) << 12) | d[2];
		uint8_t piece[3] = { (uint8_t)(p24 >> 16), (uint8_t)(p24 >> 8), (uint8_t)p24 };
		int32_t off = (int32_t)mod4096((int32_t)l12 - rx->sCur); // l of the call at s = 0 of this grid

		if ((rx->pieceMask != 0U) && (off != rx->pieceOff) && !NEG_PIECES)
		{
			restartCollection(rx); // M4: its l does not follow on from the pieces before (by this grid's count)
		}
		if (((rx->pieceMask >> k) & 1U) && (memcmp(rx->pieces[k], piece, 3) != 0))
		{
			restartCollection(rx); // R53: a piece that disagrees starts the collection again
		}
		if (rx->pieceMask == 0U)
		{
			rx->pieceOff = off;
		}
		memcpy(rx->pieces[k], piece, 3);
		rx->pieceMask |= (uint8_t)(1U << k);
		rx->joinL = l12;
		if (rx->pieceMask == 7U)
		{
			// R54: V0 by late entry, one more candidate (its own flags byte; a PI header is not compared, RX-A)
			memcpy(&rx->leV0[0], rx->pieces[0], 3);
			memcpy(&rx->leV0[3], rx->pieces[1], 3);
			memcpy(&rx->leV0[6], rx->pieces[2], 2);
			rx->leFlags = rx->pieces[2][2];
			rx->leJoinL = l12;
			rx->leOff = (int32_t)l12 - rx->sCur; // M6: l = s + leOff from here on, whenever the LC comes
			rx->leHave = true;
			rx->lateJoins++;
			restartCollection(rx);
			tryAll(rx);
		}
	}
}

// Which superframe of the grid the burst belongs to; onGrid false: more than SPDR_RX_SLIP_MS off this grid
static int32_t superframeOf(spdrRx_t *rx, int burst, uint32_t ms, bool *onGrid)
{
	if (rx->haveGrid == false)
	{
		rx->gridMs = ms - (60U * (uint32_t)burst);
		rx->haveGrid = true;
	}
	int32_t rel = (int32_t)(ms - (60U * (uint32_t)burst) - rx->gridMs);
	int32_t s = roundDiv(rel, 360);
	int32_t resid = rel - (360 * s);
	*onGrid = ((resid <= (int32_t)SPDR_RX_SLIP_MS) && (resid >= -(int32_t)SPDR_RX_SLIP_MS));
	if (NEG_SLIP && (rx->lastBurst >= 0))
	{
		// 1.3.37: the gap rounded to bursts, then the letter on top
		int k = (rx->lastBurst + (int)(((ms - rx->lastBurstMs) + 30U) / 60U)) / 6;
		s = rx->sCur + (((k == 0) && (burst <= rx->lastBurst)) ? 1 : k);
		*onGrid = true;
	}
	return s;
}

// How many of the burst's 12 clear late-entry bits differ from what a call with this V0 and flags byte sends at
// letter burst of superframe l (M2's resume, M14)
static int burstMiss(const uint8_t v0[8], uint8_t flagsEnc, uint16_t l, int burst, const uint8_t in27[27])
{
	uint16_t w12[SPDR_LE_WORDS];
	uint32_t w24[SPDR_LE_WORDS];
	spdr_le_words(v0, flagsEnc, l, w12);
	for (unsigned j = 0; j < SPDR_LE_WORDS; j++)
	{
		w24[j] = spdr_golay24(w12[j]);
	}
	int miss = 0;
	for (int j = 0; j < 3; j++)
	{
		uint8_t p[SPDR_PLACES];
		ambe_fec_result_t res;
		ambeFecDecode(&in27[9 * j], p, &res);
		uint8_t nibble = (uint8_t)(p[45] | (p[46] << 1) | (p[47] << 2) | (p[48] << 3));
		miss += __builtin_popcount((unsigned)(nibble ^ spdr_le_nibble(w24, burst, j)));
		wipe(p, sizeof(p));
	}
	return miss;
}

// M2: a burst after a 390 ms end belongs to the call that ended: on its timing (within SPDR_RX_SLIP_MS) and at most
// one of its 12 clear late-entry bits differs from that call's words for its superframe. Returns the bits that differ,
// 12 when off its timing. M11 (1.3.39): 0 resumes at once (another call: 1 in 4096, 1 in 256 when its l bits match
// ours); else SPDR_RX_RESUME_FITS bursts of at most 1 are needed.
static int resumeMiss(const spdrRx_t *rx, int burst, const uint8_t in27[27], uint32_t ms)
{
	int32_t x = (int32_t)(ms - (60U * (uint32_t)burst) - rx->resAMs);
	int32_t s = roundDiv(x, 360);
	int32_t r = x - (360 * s);
	if ((r > (int32_t)SPDR_RX_SLIP_MS) || (r < -(int32_t)SPDR_RX_SLIP_MS))
	{
		return 12;
	}
	return burstMiss(&rx->resPi10[2], rx->resPi10[0], mod4096(s), burst, in27);
}

void spdr_rx_burst(spdrRx_t *rx, int burst, const uint8_t in27[27], uint32_t ms)
{
	uint8_t p[3][SPDR_PLACES], out[SPDR_PLACES], nibble[3];
	ambe_fec_result_t res[3];
	bool onGrid;

	if ((burst < 0) || (burst > 5) || ((rx->state == SPDR_RX_REFUSED) && rx->refusedByFlags))
	{
		return;
	}
	if (rx->state == SPDR_RX_IDLE)
	{
		newCall(rx); // joined late: a call is on the air
	}
	if (rx->resHave)
	{
		// M2: the call that timed out, by its own headers and timing (paired and key-checked again; public bytes only),
		// when the burst is on its timing, its 12 clear bits are the ones that call sends in this superframe, and no
		// header came since (a header is a new reception: its own call)
		// M11 (1.3.39): up to SPDR_RX_RESUME_TRIES bursts are looked at, and SPDR_RX_RESUME_FITS of them must fit
		// (the call's own embedded LC, read between the tries, is not a new header)
		bool ownLcOnly = ((rx->numLc == 0U) || ((rx->numLc == 1U) && (memcmp(rx->candLc[0], rx->resLc9, 9) == 0)));
		bool open = (((int32_t)(ms - rx->resAtMs) <= (int32_t)RESUME_MS) && (rx->state == SPDR_RX_WAIT) &&
				(rx->numPi == 0U) && ownLcOnly);
		bool go = false;
		if (open)
		{
			rx->resTries++;
			int miss = resumeMiss(rx, burst, in27, ms);
			if (miss <= 1)
			{
				rx->resFits++;
			}
			go = (NEG_M11 ? (miss <= 1) : ((miss == 0) || (rx->resFits >= SPDR_RX_RESUME_FITS)));
			open = ((go == false) && (NEG_M11 == 0) && (rx->resTries < SPDR_RX_RESUME_TRIES));
		}
		if (go)
		{
			if (inList(&rx->candPi[0][0], rx->numPi, 10U, rx->resPi10, 10U) == false)
			{
				addPi(rx, rx->resPi10, rx->resAMs);
			}
			if (inList(&rx->candLc[0][0], rx->numLc, 9U, rx->resLc9, 9U) == false)
			{
				addList(&rx->candLc[0][0], &rx->numLc, 9U, rx->resLc9);
			}
			rx->resumes++;
			tryAll(rx);
		}
		if (open == false)
		{
			forgetResume(rx); // resumed, or not this call
		}
	}

	int32_t s = superframeOf(rx, burst, ms, &onGrid);
	if (onGrid == false)
	{
		// Another call's timing (its bursts do not fall on this grid)
		if ((rx->state == SPDR_RX_PLAY) && ((int32_t)(ms - rx->lastFitMs) <= (int32_t)SPDR_RX_LOST_MS))
		{
			rx->burstsIgnored++; // never played; the playing call goes on
			return;
		}
		if (rx->state == SPDR_RX_PLAY)
		{
			dropCallLost(rx, ms); // R66: nothing of the playing call for 390 ms
		}
		forgetGrid(rx); // a new call: its own grid, its own collection
		rx->regrids++;
		s = superframeOf(rx, burst, ms, &onGrid);
	}
	// M10: after a muted burst, at most 1 of the 12 bits may differ (a chance fit of another call's burst: 1 in
	// 315, 1 in 28 when its l bits match ours); while bursts keep fitting, at most 2 (bit errors of a weak signal)
	int limit = (((rx->badBursts > 0U) && (NEG_M10 == 0)) ? (int)SPDR_RX_BURST_REFIT : (int)SPDR_RX_BURST_MISS);
	if ((rx->state == SPDR_RX_PLAY) && (rx->sCur >= 0) && (s > rx->sCur) && (NEG_M14 == 0) &&
			(burstMiss(rx->v0, rx->flagsEnc, mod4096(s + rx->lOff), burst, in27) >= limit))
	{
		// M14: a burst with a wrong letter, or far out, would open a later superframe and make the true bursts of
		// that superframe look out of order; only a burst that fits the call's words there may open it. Nothing of
		// the call for SPDR_RX_LOST_MS ends it, as for a burst that is muted (M7)
		if ((int32_t)(ms - rx->lastFitMs) <= (int32_t)SPDR_RX_LOST_MS)
		{
			rx->burstsIgnored++;
			rx->opensRefused++;
			if (NEG_M15 == 0)
			{
				// M15 (1.3.40): a refused burst is a bad burst too (the stricter M10 limit, the M16 refit)
				if (rx->badBursts < 255U)
				{
					rx->badBursts++;
				}
				rx->refits = 0;
			}
			return;
		}
		dropCallLost(rx, ms); // the burst is then taken as one of a new call (WAIT)
	}
	if ((rx->lastBurst >= 0) && ((s < rx->sCur) || ((s == rx->sCur) && (burst <= rx->lastBurst))))
	{
		rx->burstsIgnored++; // a burst again, or one out of order (the chip, or a replay): nothing
		return;
	}

	bool opened = false;
	if ((rx->sfStarted == false) || (s != rx->sCur))
	{
		opened = true;
		if (rx->sfStarted)
		{
			finishSuperframe(rx, false); // the last one never reached burst F
		}
		rx->sfStarted = true;
		rx->sCur = s;
		rx->burstMask = 0;
		memset(rx->w24, 0, sizeof(rx->w24));
		if (rx->state == SPDR_RX_PLAY)
		{
			rx->l = mod4096(s + rx->lOff);
			spdr_voice_keystream(rx->key, rx->call.c0, rx->l, rx->ks); // R42
			rx->ksValid = true;
			expectWords(rx);
		}
		else
		{
			rx->ksValid = false;
		}
	}
	int8_t prevBurst = rx->lastBurst;
	uint32_t prevBurstMs = rx->lastBurstMs;
	uint8_t prevMask = rx->burstMask;      // M19
	uint32_t prevW24[SPDR_LE_WORDS];
	memcpy(prevW24, rx->w24, sizeof(prevW24));
	rx->lastBurst = (int8_t)burst;
	rx->lastBurstMs = ms;
	rx->burstMask |= (uint8_t)(1U << burst);

	int miss = 0;
	for (int j = 0; j < 3; j++)
	{
		ambeFecDecode(&in27[9 * j], p[j], &res[j]);
		nibble[j] = (uint8_t)(p[j][45] | (p[j][46] << 1) | (p[j][47] << 2) | (p[j][48] << 3));
		rx->w24[j] |= ((uint32_t)nibble[j]) << (20 - (4 * burst));
		miss += __builtin_popcount((unsigned)(nibble[j] ^ spdr_le_nibble(rx->wantW24, burst, j)));
	}

	// RX-B: the burst's 12 clear late-entry bits against the playing call's words for superframe l. A burst that
	// misses 3 or more is muted (another call's burst, decrypted with this call's keystream, would be noise).
	// M7 (1.3.38): the call is kept through such bursts (a fade or bit errors); it plays again with the next burst that
	// fits. It is dropped by R53 (two bad superframes) or when nothing has fitted for SPDR_RX_LOST_MS.
	bool burstBad = false;
	bool keepPlace = true; // M14: false for a burst that does not fit and did not open its superframe (not heard)
	if ((rx->state == SPDR_RX_PLAY) && rx->ksValid)
	{
		if ((miss >= limit) && !NEG_BURSTS)
		{
			burstBad = true;
			rx->burstsMuted++;
			if ((opened == false) && (NEG_M14 == 0))
			{
				// M14: a burst that does not fit (a late one, a wrong letter) is muted and does not move the place in
				// the superframe either, so the true bursts after it are not taken as out of order
				rx->lastBurst = prevBurst;
				rx->lastBurstMs = prevBurstMs;
				keepPlace = false; // its frames are not queued either: the true burst of that place may still come
				if (NEG_M19 == 0)
				{
					// M19 (1.3.40): nor its clear bits and its place in the superframe's collection (not heard)
					rx->burstMask = prevMask;
					memcpy(rx->w24, prevW24, sizeof(prevW24));
				}
			}
			if (rx->badBursts < 255U)
			{
				rx->badBursts++;
			}
			rx->refits = 0;
			if (NEG_DROP2 ? (rx->badBursts >= 2U) : ((int32_t)(ms - rx->lastFitMs) > (int32_t)SPDR_RX_LOST_MS))
			{
				if (NEG_DROP2)
				{
					dropCall(rx);
				}
				else
				{
					dropCallLost(rx, ms); // the call timer
				}
			}
		}
		else if ((rx->badBursts > 0U) && (NEG_M16 == 0) && (miss != 0) && ((rx->refits + 1U) < SPDR_RX_REFIT_FITS))
		{
			// M16 (1.3.40): after a muted burst, one fitting burst may be another call's by chance: it stays silent and
			// keeps the stricter limit and the call timer, until SPDR_RX_REFIT_FITS fit in a row (or one with all 12 right)
			rx->refits++;
			rx->heldFits++;
			burstBad = true;
		}
		else
		{
			rx->badBursts = 0;
			rx->refits = 0;
			rx->lastFitMs = ms;
			if (NEG_M13 == 0)
			{
				// M13: follow the sender's clock (crystal drift) by a small part of each fitting burst's offset
				int32_t resid = (int32_t)(ms - (60U * (uint32_t)burst) - rx->gridMs) - (360 * s);
				int32_t nudge = resid / SPDR_RX_NUDGE_DIV;
				nudge = ((nudge > SPDR_RX_NUDGE_MAX_MS) ? SPDR_RX_NUDGE_MAX_MS : ((nudge < -SPDR_RX_NUDGE_MAX_MS) ? -SPDR_RX_NUDGE_MAX_MS : nudge));
				if (nudge != 0)
				{
					rx->gridMs += (uint32_t)nudge;
					rx->gridNudges++;
				}
			}
		}
	}

	for (int j = 0; j < 3; j++)
	{
		int f = (burst * 3) + j;
#if defined(SPDR_RX_NEG_EARLY)
		if (rx->state != SPDR_RX_PLAY)
		{
			push(rx, p[j], SPDR_RXF_VOICE, (uint8_t)f);
		}
#endif
		if ((rx->state == SPDR_RX_PLAY) && rx->ksValid && (keepPlace || NEG_M14))
		{
			spdr_frame_places(rx->ks, f, p[j], nibble[j], out);
			uint8_t kind = ((res[j].c0_failed || burstBad) ? SPDR_RXF_C0_LOST :
					(spdr_frame_is_silence(out) ? SPDR_RXF_SILENCE : SPDR_RXF_VOICE));
			push(rx, out, kind, (uint8_t)f);
		}
	}
	wipe(p, sizeof(p));
	wipe(out, sizeof(out));
	wipe(nibble, sizeof(nibble));

	if (burst == 5)
	{
		finishSuperframe(rx, (rx->burstMask == 0x3FU));
		rx->sfStarted = false;
		if (rx->state != SPDR_RX_PLAY)
		{
			wipe(rx->ks, sizeof(rx->ks));
			rx->ksValid = false;
		}
	}
}

bool spdr_rx_ids(const spdrRx_t *rx, uint32_t *dst, uint32_t *src, bool *privateCall)
{
	if (rx->state != SPDR_RX_PLAY)
	{
		return false;
	}
	*dst = rx->dst;
	*src = rx->src;
	*privateCall = rx->privateCall;
	return true;
}

bool spdr_rx_refused_v0(const spdrRx_t *rx, const uint8_t v0[8])
{
	return (rx->haveBadV0 && (memcmp(rx->badV0, v0, 8) == 0));
}

bool spdr_rx_take(spdrRx_t *rx, spdrRxFrame_t *out)
{
	if (rx->qIn == rx->qOut)
	{
		return false;
	}
	*out = rx->q[rx->qOut % SPDR_RXQ_FRAMES];
	wipe(&rx->q[rx->qOut % SPDR_RXQ_FRAMES], sizeof(spdrRxFrame_t));
	__asm__ volatile("" ::: "memory"); // the entry is read before the interrupt may write it again
	rx->qOut++;
	return true;
}

// The assembler (R27, R32, R33)

void spdr_rx_asm_reset(spdrRxAsm_t *a)
{
	wipe(a, sizeof(*a));
}

static spdrAsm_t erasure(spdrRxAsm_t *a, uint8_t c2[SPDR_C2_BYTES_1600], uint16_t *gainQ8)
{
	if (a->erasures < 255U)
	{
		a->erasures++;
	}
	if ((a->haveLast == false) || (a->erasures > SPDR_ASM_REPEATS))
	{
		memset(c2, 0, SPDR_C2_BYTES_1600);
		*gainQ8 = 0;
		return SPDR_ASM_MUTE;
	}
	memcpy(c2, a->last, SPDR_C2_BYTES_1600);
	*gainQ8 = (uint16_t)(256U >> a->erasures); // 1/2, 1/4, 1/8: about 6 dB lower each time (T3: by ear later)
	return SPDR_ASM_REPEAT;
}

static spdrAsm_t good(spdrRxAsm_t *a, uint8_t c2[SPDR_C2_BYTES_1600], uint16_t *gainQ8)
{
	memcpy(a->last, c2, SPDR_C2_BYTES_1600);
	a->haveLast = true;
	a->erasures = 0;
	*gainQ8 = 256;
	return SPDR_ASM_PLAY;
}

spdrAsm_t spdr_rx_assemble(spdrRxAsm_t *a, const spdrRxFrame_t *f, uint8_t c2[SPDR_C2_BYTES_1600], uint16_t *gainQ8)
{
	uint8_t p[SPDR_PLACES];
	spdrAsm_t r;

	if ((a->started == false) || (a->call != f->call) || (a->rate != f->rate))
	{
		spdr_rx_asm_reset(a);
		a->started = true;
		a->call = f->call;
		a->rate = f->rate;
		a->lastFrame = -1;
	}
	a->lastFrame = (int8_t)f->frame;
	memset(c2, 0, SPDR_C2_BYTES_1600);
	*gainQ8 = 0;
	spdr_places_unpack(f->places, p);

	if (f->rate == SPDR_RATE_2400)
	{
		if (f->kind == SPDR_RXF_VOICE)
		{
			spdr_unplaces_2400(p, c2);
			r = good(a, c2, gainQ8);
		}
		else
		{
			r = erasure(a, c2, gainQ8); // R32: silence, or a lost C0 (no copy at 2400)
		}
		wipe(p, sizeof(p));
		return r;
	}

	if ((f->frame % 2U) == 0U)
	{
		bool lostPair = a->haveF1; // the last pair's second frame never came
		memcpy(a->f1, p, SPDR_PLACES);
		a->f1Frame = f->frame;
		a->f1Kind = f->kind;
		a->haveF1 = true;
		wipe(p, sizeof(p));
		return (lostPair ? erasure(a, c2, gainQ8) : SPDR_ASM_NONE);
	}

	if ((a->haveF1 == false) || ((uint8_t)(a->f1Frame + 1U) != f->frame))
	{
		a->haveF1 = false;
		wipe(p, sizeof(p));
		return erasure(a, c2, gainQ8);
	}
	a->haveF1 = false;
	if ((a->f1Kind == SPDR_RXF_SILENCE) || (f->kind == SPDR_RXF_SILENCE) ||
			(spdr_unplaces_pair(f->rate, a->f1, (a->f1Kind != SPDR_RXF_C0_LOST), p, (f->kind != SPDR_RXF_C0_LOST), c2) == false))
	{
		r = erasure(a, c2, gainQ8);
	}
	else
	{
		r = good(a, c2, gainQ8);
	}
	wipe(p, sizeof(p));
	wipe(a->f1, sizeof(a->f1));
	return r;
}

int spdr_rx_missing(const spdrRxAsm_t *a, const spdrRxFrame_t *f)
{
	int n = 0;

	if ((a->started == false) || (a->call != f->call) || (a->rate != f->rate) || (a->lastFrame < 0) || (f->frame > 17U))
	{
		return 0;
	}
	for (int g = (a->lastFrame + 1) % 18; g != (int)f->frame; g = (g + 1) % 18)
	{
		if (f->rate == SPDR_RATE_2400)
		{
			n++;
		}
		else if (((g % 2) == 0) && (((g + 1) % 18) != (int)f->frame))
		{
			n++; // a whole pair lost (a pair that lost one frame is an erasure in spdr_rx_assemble)
		}
	}
	return n;
}

spdrAsm_t spdr_rx_assemble_lost(spdrRxAsm_t *a, uint8_t c2[SPDR_C2_BYTES_1600], uint16_t *gainQ8)
{
	a->haveF1 = false;
	return erasure(a, c2, gainQ8);
}

#endif /* ENABLE_SPDR */
