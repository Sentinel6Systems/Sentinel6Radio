/*
 * Sentinel6 SPDR at 3200: the plan of the slots and the guard. See include/functions/s6_spdr_both.h.
 */
#include "functions/s6_spdr_both.h"

#if defined(ENABLE_SPDR)

#include "functions/s6_spdr_start.h"

const uint8_t s6BothSyncHandheld[6] = { 0xD5, 0xD7, 0xF7, 0x7F, 0xD7, 0x57 };
const uint8_t s6BothSyncSlot[2][6] = { { 0xF7, 0xFD, 0xD5, 0xDD, 0xFD, 0x55 }, { 0xD7, 0x55, 0x7F, 0x5F, 0xF7, 0xF5 } };

enum { STAGE_START = 0, STAGE_VOICE, STAGE_END, STAGE_OVER };

static volatile bool on;
static volatile uint32_t lastMs;
static volatile uint8_t syncSlot;
static volatile uint32_t syncMs;

void s6BothPlanStart(s6BothPlan_t *p, bool gps)
{
	p->stage = STAGE_START;
	p->slot = 1U;
	p->period = 0U;
	p->headers = 0U;
	p->closing = 0U;
	p->end = 0U;
	p->half = 0U;
	p->gps = gps;
}

static bool moreHeaders(uint32_t now, uint32_t voiceAtMs, uint8_t sent)
{
	return ((sent < S6_SPDR_START_HEADERS_MAX) && ((int32_t)(voiceAtMs - now) > (int32_t)(S6_BOTH_KEY_1_MS + (S6_SPDR_START_SLOT_MS / 2U))));
}

s6BothStep_t s6BothPlanNext(s6BothPlan_t *p, uint32_t now, uint32_t voiceAtMs, bool wanted, bool mayEnd)
{
	s6BothStep_t s = { S6_BOTH_OVER, p->slot, 0U, false, false };

	if (p->stage == STAGE_START)
	{
		if (p->slot == 1U)
		{
			if ((p->period != 1U) || (moreHeaders(now, voiceAtMs, p->headers) == false))
			{
				p->period++;
			}
			p->headers = (uint8_t)(p->headers + ((p->period == 1U) ? 1U : 0U));
			if (p->period > SPDR32_START_PERIODS)
			{
				p->stage = STAGE_VOICE;
			}
		}
		if (p->stage == STAGE_START)
		{
			switch (spdr32_start_plan(p->period, p->slot, p->gps, &s.info))
			{
				case SPDR32_KEY:      s.what = S6_BOTH_KEY; break;
				case SPDR32_LOCATION: s.what = S6_BOTH_LOCATION; break;
				default:              s.what = S6_BOTH_HEADER; break;
			}
			s.micStart = ((p->period == (SPDR32_START_PERIODS - 1U)) && (p->slot == 2U)); // as at the other rates: 30 ms before P9
		}
	}
	if (p->stage == STAGE_VOICE)
	{
		if (((p->half % 12U) == 0U) && (wanted == false) && (p->half >= (12U * S6_SPDR_ROUNDS_MIN)))
		{
			if (mayEnd || (p->closing >= S6_BOTH_CLOSE_ROUNDS))
			{
				p->stage = STAGE_END;
			}
			p->closing++;
		}
		if (p->stage == STAGE_VOICE)
		{
			s.what = S6_BOTH_VOICE;
			p->half++;
		}
	}
	if (p->stage == STAGE_END)
	{
		if (p->end >= (p->gps ? 8U : 2U))
		{
			p->stage = STAGE_OVER;
		}
		else
		{
			s.firstEnd = (p->end == 0U);
			s.what = (((p->end >= 2U) && (p->slot == 1U)) ? S6_BOTH_LOCATION : S6_BOTH_END);
			s.info = ((s.what == S6_BOTH_LOCATION) ? (uint8_t)((p->end - 2U) / 2U) : 0U);
			p->end++;
		}
	}
	p->slot = (uint8_t)(3U - p->slot);
	return s;
}

void s6BothOn(uint32_t now)
{
	lastMs = now;
	on = true;
}

void s6BothOff(void)
{
	on = false;
}

bool s6BothIsOn(void)
{
	return on;
}

bool s6BothTickMustStop(uint32_t now)
{
	if (on && ((uint32_t)(now - lastMs) > S6_BOTH_SILENT_MS) && ((uint32_t)(now - lastMs) < 0x80000000U))
	{
		on = false;
		return true;
	}
	return false;
}

void s6BothSyncPlan(uint32_t now, uint8_t slot)
{
	syncSlot = 0U; // the tick comes between any two lines here
	syncMs = now + S6_BOTH_SYNC_MS;
	syncSlot = slot;
}

uint8_t s6BothSyncPlanned(void)
{
	return syncSlot;
}

uint8_t s6BothSyncDue(uint32_t now)
{
	uint8_t slot = syncSlot;

	return (((slot != 0U) && ((int32_t)(now - syncMs) >= 0)) ? slot : 0U);
}

void s6BothSyncDone(void)
{
	syncSlot = 0U;
}

#endif
