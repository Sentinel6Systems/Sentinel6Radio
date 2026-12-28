/*
 * Sentinel6 SPDR stage 4: the radio side of the SPDR receiver. See include/functions/s6_spdr_rx.h.
 */
#include "functions/s6_spdr_rx.h"

#if defined(S6_SPDR_SENDER)

#include <string.h>
#include "main.h"
#include "functions/sound.h"
#include "functions/ticks.h"
#include "crypto/spdr_rx.h"
#include "crypto/spdr_pos.h"
#include "functions/s6_spdr_callcard.h"
#include "functions/s6_spdr_both_rx.h"

static spdrRx_t s6Rx;
static spdrRxAsm_t s6Asm;
static volatile uint32_t s6LastBurstMs; // the last burst, voice LC header or PI header heard (the R66 390 ms end)
static bool s6DecOpen;
static uint8_t s6DecCall;
static uint8_t s6DecRate;
static int16_t s6RxPcm[320];        // one Codec 2 frame of sound (2400: 160 samples; 1600 and 1200: 320)
static uint32_t s6RxPcmDropped;     // decoded frames the sound buffers had no room for (diagnostics)

// 1.3.63: the position packet. s6PosAsm and s6PosPkt: the interrupt's (s6PosReady hands the packet to the task).
// 1.3.66: s6Card: what the CALL card shows for the SPDR caller (functions/s6_spdr_callcard.h), wiped when its time
// is up. Changed only by hrc6000Task inside a critical section.
static spdrPosAsm_t s6PosAsm;
static uint8_t s6PosPkt[SPDR_POS_PACKET_BYTES];
static volatile bool s6PosReady;
static s6Cc_t s6Card;

// 1.3.36: the headers restart the 390 ms end too. In 1.3.35 only the voice bursts did: a call's LC and PI headers
// found the time of the previous call's last burst, seconds old, and the end (s6SpdrRxPlay) wiped them at once;
// every call then waited for late entry (2 to 5 s on the bench).
static void heard(void)
{
	s6LastBurstMs = ticksGetMillis();
}

void s6SpdrRxChannel(const uint8_t *key, uint32_t ownId, uint32_t contactId, const uint32_t *groups, int numGroups)
{
	heard(); // a reception starts
	spdr_rx_channel(&s6Rx, key, ownId, contactId, groups, numGroups);
	s6R32Channel(key, ownId, contactId, groups, numGroups);
}

void s6SpdrRxLc(const uint8_t lc9[9], bool isHeader)
{
	if (isHeader)
	{
		heard();
	}
	spdr_rx_lc(&s6Rx, lc9, isHeader);
	s6R32Lc(lc9);
}

void s6SpdrRxPi(const uint8_t pi10[10])
{
	uint32_t now = ticksGetMillis();
	s6LastBurstMs = now; // heard(): the 390 ms end
	spdr_rx_pi(&s6Rx, pi10, now);
	s6R32Pi(pi10);
}

// 1.3.38 (M5): the receiver counts superframes from its own time of the voice bursts (spdr_rx.c, RX-D); s6LastBurstMs
// is only the 390 ms end, which the headers restart too
void s6SpdrRxBurst(int burst, const uint8_t in27[27])
{
	uint32_t now = ticksGetMillis();
	s6LastBurstMs = now;
	spdr_rx_burst(&s6Rx, burst, in27, now);
}

bool s6SpdrRxTerminator(const uint8_t lc9[9])
{
	return spdr_rx_terminator(&s6Rx, lc9);
}

void s6SpdrRxEnd(void)
{
	spdr_rx_end(&s6Rx);
}

bool s6SpdrRxPlaying(void)
{
	return (spdr_rx_playing(&s6Rx) || s6R32Playing());
}

bool s6SpdrRxWrongKey(void)
{
	return ((s6Rx.state == SPDR_RX_REFUSED) && (s6Rx.refusedByFlags == false) && (s6SpdrRxPlaying() == false));
}

bool s6SpdrRxIsBoth(void)
{
	return s6R32Playing();
}

bool s6SpdrRxWantsBoth(void)
{
	return (spdr_rx_playing(&s6Rx) == false);
}

void s6SpdrWipe(void *p, unsigned int n)
{
	spdr_rx_wipe(p, (size_t)n);
}

uint32_t s6SpdrRxCallNumber(void)
{
	uint32_t n;

	if (s6R32Playing())
	{
		return (s6R32CallNo() | 0xC0000000U);
	}
	taskENTER_CRITICAL();
	n = (spdr_rx_playing(&s6Rx) ? (s6Rx.plays | 0x80000000U) : 0U);
	taskEXIT_CRITICAL();
	return n;
}

void s6SpdrRxPosData(int dataType, const uint8_t in12[12])
{
	if (s6PosReady)
	{
		return; // the task has not opened the last one yet
	}
	if (spdr_pos_asm_feed(&s6PosAsm, dataType, in12, ticksGetMillis(), s6PosPkt))
	{
		s6PosReady = true;
	}
}

// hrc6000Task: the call card follows the receiver; open a whole packet with the channel's key
static void positionTask(void)
{
	uint32_t now = ticksGetMillis();
	uint8_t pkt[SPDR_POS_PACKET_BYTES];
	const uint8_t *key;
	uint32_t dst = 0, src = 0;
	int32_t lat = 0, lon = 0;

	bool priv = false;
	uint8_t v0[8];

	taskENTER_CRITICAL();
	if (s6R32Ids(&dst, &src, &priv, v0) && ((src & 0xFFFFFFU) != 0U)) // a call at 3200
	{
		s6CcPlaying(&s6Card, (src & 0xFFFFFFU), priv, v0);
	}
	else if (spdr_rx_ids(&s6Rx, &dst, &src, &priv) && ((src & 0xFFFFFFU) != 0U)) // the call plays: its decrypted caller
	{
		s6CcPlaying(&s6Card, (src & 0xFFFFFFU), priv, s6Rx.v0);
	}
	else
	{
		if (s6Card.wait.have && spdr_rx_refused_v0(&s6Rx, s6Card.wait.v0) && (s6R32KnowsV0(s6Card.wait.v0) == false))
		{
			s6CcWaitDrop(&s6Card); // 1.5.1: a call at a wrong rate shows nothing
		}
		s6CcNotPlaying(&s6Card, now); // the over ended: shown S6_SPDR_POS_SHOW_MS more, then wiped
	}
	bool ready = s6PosReady;
	if (ready)
	{
		memcpy(pkt, s6PosPkt, sizeof(pkt));
		spdr_rx_wipe(s6PosPkt, sizeof(s6PosPkt));
		s6PosReady = false;
	}
	key = s6Rx.key;
	taskEXIT_CRITICAL();
	if (ready == false)
	{
		return;
	}

	spdrPosOpen_t opened = spdr_pos_open(key, pkt, &dst, &src, &lat, &lon);
	if ((opened == SPDR_POS_OPEN_FIX) || (opened == SPDR_POS_OPEN_NO_FIX))
	{
		taskENTER_CRITICAL();
		if (spdr_rx_destination_ok(&s6Rx, dst) && ((src & 0xFFFFFFU) != 0U))
		{
			// the packet's V0 (block 1, bytes 0-7) tells which call it belongs to
			s6CcPacket(&s6Card, now, &pkt[SPDR_POS_BURST_BYTES], (src & 0xFFFFFFU), (opened == SPDR_POS_OPEN_FIX), lat, lon);
		}
		taskEXIT_CRITICAL();
	}
	spdr_rx_wipe(pkt, sizeof(pkt));
	spdr_rx_wipe(&dst, sizeof(dst));
	spdr_rx_wipe(&src, sizeof(src));
	spdr_rx_wipe(&lat, sizeof(lat));
	spdr_rx_wipe(&lon, sizeof(lon));
}

void s6SpdrCardForget(void)
{
	taskENTER_CRITICAL();
	spdr_rx_end(&s6Rx);
	s6R32Stop();
	spdr_pos_asm_wipe(&s6PosAsm);
	spdr_rx_wipe(s6PosPkt, sizeof(s6PosPkt));
	s6PosReady = false;
	s6CcForget(&s6Card);
	taskEXIT_CRITICAL();
}

static void cardViewOut(const s6CcView_t *v, s6SpdrCardView_t *out)
{
	out->live = v->live;
	out->privateCall = v->privateCall;
	out->src = v->src;
	out->pos = (uint8_t)v->pos;
	out->latDeg = (double)v->latE7 / 10000000.0;
	out->lonDeg = (double)v->lonE7 / 10000000.0;
}

bool s6SpdrCardGet(s6SpdrCardView_t *out)
{
	s6CcView_t v;
	bool ok;

	taskENTER_CRITICAL();
	ok = s6CcGet(&s6Card, ticksGetMillis(), &v);
	taskEXIT_CRITICAL();
	if (ok)
	{
		cardViewOut(&v, out);
	}
	spdr_rx_wipe(&v, sizeof(v));
	return ok;
}

void s6SpdrCardWaitRelease(void)
{
	taskENTER_CRITICAL();
	s6CcWaitRelease(&s6Card);
	taskEXIT_CRITICAL();
}

bool s6SpdrCardLoneTake(s6SpdrCardView_t *out)
{
	s6CcView_t v;
	bool ok;

	taskENTER_CRITICAL();
	ok = s6CcLoneTake(&s6Card, &v);
	taskEXIT_CRITICAL();
	if (ok)
	{
		cardViewOut(&v, out);
	}
	spdr_rx_wipe(&v, sizeof(v));
	return ok;
}

uint32_t s6SpdrCardCalls(void)
{
	return s6Card.calls;
}

uint32_t s6SpdrCardNumber(void)
{
	s6CcView_t v;
	uint32_t n;

	taskENTER_CRITICAL();
	n = (s6CcGet(&s6Card, ticksGetMillis(), &v) ? (s6Card.seq | 0x80000000U) : 0U);
	taskEXIT_CRITICAL();
	spdr_rx_wipe(&v, sizeof(v));
	return n;
}

// One Codec 2 frame of sound into the sound buffers (80 samples each), at gainQ8 / 256; MUTE gives silence
static void play(spdrAsm_t r, const uint8_t *c2, uint16_t gainQ8)
{
	int n = (((s6DecRate == SPDR_RATE_2400) || (s6DecRate == SPDR_RATE_3200)) ? 160 : 320);

	if ((r == SPDR_ASM_NONE) || (spdrC2RxSamples() != n))
	{
		return;
	}
	if (r == SPDR_ASM_MUTE)
	{
		memset(s6RxPcm, 0, sizeof(s6RxPcm)); // R33: muted; the decoder is not run
	}
	else
	{
		spdrC2RxDecode(s6RxPcm, c2);
		if (gainQ8 != 256U)
		{
			for (int i = 0; i < n; i++)
			{
				s6RxPcm[i] = (int16_t)(((int32_t)s6RxPcm[i] * (int32_t)gainQ8) / 256);
			}
		}
	}

	int buffers = (n * 2) / WAV_BUFFER_SIZE;
	taskENTER_CRITICAL();
	if (soundMelodyIsPlaying() || ((WAV_BUFFER_COUNT - wavbuffer_count) < (buffers + 1)))
	{
		s6RxPcmDropped++; // voice prompts first, as for DMR; a full line drops this frame
	}
	else
	{
		for (int b = 0; b < buffers; b++)
		{
			soundSetupBuffer();
			memcpy((uint8_t *)currentWaveBuffer, &s6RxPcm[b * (WAV_BUFFER_SIZE / 2)], WAV_BUFFER_SIZE);
			soundStoreBuffer();
		}
	}
	taskEXIT_CRITICAL();
}

// 3200: one frame each time, while there is room: a block brings six at once
static void playBoth(void)
{
	uint8_t c2[SPDR32_FRAME];
	uint16_t gain;

	if ((s6R32Playing() == false) || ((WAV_BUFFER_COUNT - wavbuffer_count) < 7))
	{
		return;
	}
	spdr32Sound_t r = s6R32Take(c2, &gain);
	if (r == SPDR32_NONE)
	{
		return;
	}
	if ((s6DecOpen == false) || (s6DecCall != s6R32CallNo()) || (s6DecRate != SPDR_RATE_3200) || (spdrC2RxSamples() == 0))
	{
		s6DecOpen = spdrC2RxOpen(SPDR_RATE_3200);
		s6DecCall = s6R32CallNo();
		s6DecRate = SPDR_RATE_3200;
	}
	if (wavbuffer_count == 0)
	{
		play(SPDR_ASM_MUTE, NULL, 0U); // a little silence first: the next block may need more time for its repair
		play(SPDR_ASM_MUTE, NULL, 0U);
	}
	play(((r == SPDR32_MUTE) ? SPDR_ASM_MUTE : SPDR_ASM_PLAY), c2, gain);
	memset(c2, 0, sizeof(c2));
}

// One radio plays one call: the newest whose key check was right
static void newestCallWins(void)
{
	static bool was = false;

	s6R32Task();
	if (s6R32OpenedTake())
	{
		taskENTER_CRITICAL();
		spdr_rx_end(&s6Rx);
		taskEXIT_CRITICAL();
	}
	else if (s6R32Playing() && spdr_rx_playing(&s6Rx) && (was == false))
	{
		taskENTER_CRITICAL();
		s6R32Stop();
		taskEXIT_CRITICAL();
	}
	was = spdr_rx_playing(&s6Rx);
}

void s6SpdrRxPlay(void)
{
	spdrRxFrame_t f;
	uint8_t c2[SPDR_C2_BYTES_1600];
	uint16_t gain;

	// R66: the bursts stopped for 390 ms (no terminator was heard). 1.3.36: decided inside the critical section, so
	// a burst or header interrupt cannot land between reading the time heard and the clock; a time heard after
	// the clock was read (a negative age) is never an end.
	taskENTER_CRITICAL();
	if (s6Rx.state != SPDR_RX_IDLE)
	{
		uint32_t nowMs = ticksGetMillis();
		int32_t age = (int32_t)(nowMs - s6LastBurstMs);
		if (age > (int32_t)S6_SPDR_RX_END_MS)
		{
			spdr_rx_timeout(&s6Rx, nowMs); // 1.3.38 (M2): bursts on the call's timing may resume it
		}
	}
	taskEXIT_CRITICAL();

	newestCallWins();
	positionTask(); // 1.3.63: a position packet heard, and the end of a shown one

	while (spdr_rx_take(&s6Rx, &f))
	{
		// The decoder of this call and rate (Codec 2's state starts afresh for every call)
		if ((s6DecOpen == false) || (s6DecCall != f.call) || (s6DecRate != f.rate) || (spdrC2RxSamples() == 0))
		{
			s6DecOpen = spdrC2RxOpen(f.rate);
			s6DecCall = f.call;
			s6DecRate = f.rate;
		}
		int lost = spdr_rx_missing(&s6Asm, &f);
		for (int i = 0; i < lost; i++)
		{
			spdrAsm_t r = spdr_rx_assemble_lost(&s6Asm, c2, &gain);
			play(r, c2, gain);
		}
		spdrAsm_t r = spdr_rx_assemble(&s6Asm, &f, c2, &gain);
		play(r, c2, gain);
		memset(c2, 0, sizeof(c2));
		memset(&f, 0, sizeof(f));
	}

	playBoth();
	if ((s6Rx.state == SPDR_RX_IDLE) && (s6R32Playing() == false) && s6DecOpen)
	{
		spdrC2RxClose();
		s6DecOpen = false;
		spdr_rx_asm_reset(&s6Asm);
		memset(s6RxPcm, 0, sizeof(s6RxPcm));
	}
}

#endif /* S6_SPDR_SENDER */
