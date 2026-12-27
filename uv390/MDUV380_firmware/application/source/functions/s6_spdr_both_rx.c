/*
 * Sentinel6 SPDR at 3200, the receiving side on the radio. See include/functions/s6_spdr_both_rx.h.
 */
#include "functions/s6_spdr_both_rx.h"
#include "functions/s6_spdr_tx.h"

#if defined(S6_SPDR_SENDER)

#include <string.h>
#include "main.h"
#include "functions/sound.h"
#include "functions/ticks.h"

#if defined(__arm__)
#define S6_R32_CCM __attribute__((section(".ccmram")))
#else
#define S6_R32_CCM
#endif

typedef enum { R32_CHANNEL = 0, R32_LC, R32_PI, R32_END, R32_BURST } r32Kind_t;
typedef struct { uint8_t kind, letter; uint32_t ms; union { int8_t soft[SPDR32_BURST_BITS]; uint8_t bytes[12]; } u; } r32Heard_t;
#define R32_LINE  16U // a power of 2; two or three entries every 30 ms, the task is away for 40 ms at most

static spdr32Rx_t rx S6_R32_CCM;         // set by s6R32Channel before anything uses it
static r32Heard_t line[R32_LINE] S6_R32_CCM;
static volatile uint8_t lineIn, lineOut; // written by the interrupt, by the task
static struct { const uint8_t *key; uint32_t ownId, contactId; const uint32_t *groups; int numGroups; } channel;
static volatile bool ready;               // rx is set up
static volatile bool heard;               // a call plays, or its last sound is still to come out
static volatile bool ending;
static volatile bool drained;
static volatile bool ended;
static volatile uint32_t endMs;
static uint8_t callLc[9];                 // of the call that plays, then of the one that has ended (public bytes)
static bool opened;
static uint8_t rxCallNo;                  // the receiver's number of it; a new channel starts at 0 again
static uint8_t callNo;                    // ours: another number for every call

static r32Heard_t *put(r32Kind_t kind)
{
	if ((uint8_t)(lineIn - lineOut) >= R32_LINE)
	{
		return NULL;
	}
	r32Heard_t *h = &line[lineIn & (R32_LINE - 1U)];
	h->kind = (uint8_t)kind;
	h->ms = ticksGetMillis();
	return h;
}

static void done(void)
{
	__asm__ volatile ("" ::: "memory");
	lineIn++;
}

void s6R32Channel(const uint8_t *key, uint32_t ownId, uint32_t contactId, const uint32_t *groups, int numGroups)
{
	r32Heard_t *h = put(R32_CHANNEL);

	if (h != NULL)
	{
		channel.key = key;
		channel.ownId = ownId;
		channel.contactId = contactId;
		channel.groups = groups;
		channel.numGroups = numGroups;
		done();
	}
}

static void bytes(r32Kind_t kind, const uint8_t *b, unsigned n)
{
	r32Heard_t *h = put(kind);

	if (h != NULL)
	{
		memcpy(h->u.bytes, b, n);
		done();
	}
}

void s6R32Lc(const uint8_t lc9[9])
{
	bytes(R32_LC, lc9, 9);
}

void s6R32Pi(const uint8_t pi10[10])
{
	bytes(R32_PI, pi10, 10);
}

void s6R32Burst(uint8_t letter, const int8_t soft216[SPDR32_BURST_BITS])
{
	r32Heard_t *h = put(R32_BURST);

	if (h != NULL)
	{
		h->letter = letter;
		memcpy(h->u.soft, soft216, SPDR32_BURST_BITS);
		done();
	}
}

bool s6R32End(const uint8_t lc9[9])
{
	uint32_t now = ticksGetMillis();

	if (ended && ((uint32_t)(now - endMs) > S6_R32_ENDED_MS))
	{
		ended = false;
	}
	if (((heard == false) && (ended == false)) || (memcmp(lc9, callLc, 9) != 0))
	{
		return false;
	}
	if (heard && (ending == false))
	{
		bytes(R32_END, lc9, 9);
		endMs = now;
		ended = true;
		ending = true;
	}
	return true;
}

bool s6R32DrainedTake(void)
{
	bool d = drained;

	drained = false;
	return d;
}

bool s6R32Playing(void)
{
	return heard;
}

bool s6R32OpenedTake(void)
{
	bool o = opened;

	opened = false;
	return o;
}

void s6R32Stop(void)
{
	lineOut = lineIn;
	if (ready)
	{
		spdr32_rx_end(&rx);
	}
	heard = false;
	ending = false;
	drained = false;
	ended = false;
	opened = false;
}

static void one(const r32Heard_t *h)
{
	if (h->kind == (uint8_t)R32_CHANNEL)
	{
		uint8_t seen[8] = { 0 };

		if (ready)
		{
			memcpy(seen, rx.v0Seen, 8); // the location packet after the end mark starts a new reception: its call is still known
		}
		spdr32_rx_channel(&rx, channel.key, channel.ownId, channel.contactId, channel.groups, channel.numGroups);
		memcpy(rx.v0Seen, seen, 8);
		ready = true;
		heard = false;
		ending = false;
		drained = false;
		return;
	}
	if (ready == false)
	{
		return;
	}
	switch (h->kind)
	{
		case R32_LC:
			spdr32_rx_lc(&rx, h->u.bytes, h->ms);
			break;
		case R32_PI:
			spdr32_rx_pi(&rx, h->u.bytes, h->ms);
			break;
		case R32_END:
			(void)spdr32_rx_terminator(&rx, h->u.bytes, h->ms);
			break;
		default:
			if (ending == false)
			{
				spdr32_rx_burst(&rx, h->letter, h->u.soft, h->ms);
			}
			break;
	}
}

void s6R32Task(void)
{
	while (lineOut != lineIn)
	{
		r32Heard_t *h = &line[lineOut & (R32_LINE - 1U)];

		one(h);
		__asm__ volatile ("" ::: "memory");
		lineOut++;
		if (ready && rx.playing && ((heard == false) || (rx.callNo != rxCallNo)))
		{
			taskENTER_CRITICAL();
			memcpy(callLc, rx.call.lc9, 9);
			rxCallNo = rx.callNo;
			callNo++;
			heard = true;
			ending = false;
			drained = false;
			ended = false;
			taskEXIT_CRITICAL();
			opened = true;
		}
	}
	if (ready == false)
	{
		return;
	}
	spdr32_rx_run(&rx, ticksGetMillis());

	taskENTER_CRITICAL();
	if (heard && (rx.playing == false))
	{
		if (ending == false)
		{
			heard = false; // the signal was lost: the receiver has wiped the call
		}
		else if ((lineOut == lineIn) && (((rx.qCount == 0U) && (wavbuffer_count == 0)) || ((uint32_t)(ticksGetMillis() - endMs) > S6_R32_DRAIN_MS)))
		{
			spdr32_rx_end(&rx);
			heard = false;
			ending = false;
			drained = true;
		}
	}
	taskEXIT_CRITICAL();
}

bool s6R32Ids(uint32_t *dst, uint32_t *src, bool *privateCall, uint8_t v0[8])
{
	if ((heard == false) || (rx.playing == false))
	{
		return false;
	}
	*dst = rx.dst;
	*src = rx.src;
	*privateCall = rx.privateCall;
	memcpy(v0, rx.call.v0, 8);
	return true;
}

bool s6R32KnowsV0(const uint8_t v0[8])
{
	return (ready && (memcmp(rx.v0Seen, v0, 8) == 0));
}

uint8_t s6R32CallNo(void)
{
	return callNo;
}

spdr32Sound_t s6R32Take(uint8_t c2[SPDR32_FRAME], uint16_t *gainQ8)
{
	return ((ready && heard) ? spdr32_rx_take(&rx, c2, gainQ8) : SPDR32_NONE);
}

unsigned s6R32Agree(const uint8_t *hard27, const uint8_t *raw, unsigned first, unsigned n)
{
	unsigned same = 0U;

	for (unsigned i = 0; i < n; i++)
	{
		int8_t v = s6R32Value(raw[i]);
		unsigned bit = ((unsigned)hard27[(first + i) >> 3] >> (7U - ((first + i) & 7U))) & 1U;

		same += (((v == 0) || ((v > 0) == (bit != 0U))) ? 1U : 0U);
	}
	return same;
}

void s6R32Hard(const uint8_t *hard27, int8_t soft216[SPDR32_BURST_BITS])
{
	for (unsigned i = 0; i < SPDR32_BURST_BITS; i++)
	{
		soft216[i] = (((((unsigned)hard27[i >> 3] >> (7U - (i & 7U))) & 1U) != 0U) ? 24 : -24);
	}
}

#endif /* S6_SPDR_SENDER */
