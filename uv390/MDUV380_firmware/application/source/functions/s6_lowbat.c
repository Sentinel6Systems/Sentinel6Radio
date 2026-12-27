/*
 * S6 1.3.32: the low battery beep-beep (see s6_lowbat.h).
 */
#include <string.h>
#include "functions/s6_lowbat.h"

#if defined(S6_LOWBAT_NEG_OLD_LINES) // host-test negative control: the 1.3.32-1.3.59 levels
static const uint8_t LINES[S6_LOWBAT_LEVELS + 1] = { 0, 15, 5, 2 };
static const uint32_t INTERVALS[S6_LOWBAT_LEVELS + 1] = { 0, (5U * 60U * 1000U), (2U * 60U * 1000U), 15000U };
#else
// S6 1.3.60 (10 % every 10 min, 2 % every 5 min, 0 % every 30 s; an S6 rule for every
// battery-powered S6 radio). 0 % is a real level: the percent stays at 0 below the table's last point, so "at or below
// 0" is reached and held until the switch-off.
static const uint8_t LINES[S6_LOWBAT_LEVELS + 1] = { 0, 10, 2, 0 };
static const uint32_t INTERVALS[S6_LOWBAT_LEVELS + 1] = { 0, (10U * 60U * 1000U), (5U * 60U * 1000U), 30000U };
#endif
#if (defined(S6_LOWBAT_NEG_OLD_LINES) || defined(S6_LOWBAT_NEG_RESTART)) && defined(__arm__)
#error "S6_LOWBAT_NEG_* are host-test negative controls only"
#endif

static bool reached(uint32_t now, uint32_t at)
{
	return ((int32_t)(now - at) >= 0);
}

void s6LowBatInit(s6LowBat_t *s)
{
	memset(s, 0, sizeof(*s));
}

uint8_t s6LowBatLine(uint8_t level)
{
	return ((level <= S6_LOWBAT_LEVELS) ? LINES[level] : 0);
}

uint32_t s6LowBatIntervalMs(uint8_t level)
{
	return ((level <= S6_LOWBAT_LEVELS) ? INTERVALS[level] : 0);
}

// The deepest level whose line the percent is at or below (0: none)
static uint8_t levelFor(int percent)
{
	uint8_t level = 0;

	for (uint8_t i = 1; i <= S6_LOWBAT_LEVELS; i++)
	{
		if (percent <= (int)LINES[i])
		{
			level = i;
		}
	}

	return level;
}

// No reading counts now: the counts stand still
static void holdCounts(s6LowBat_t *s, uint32_t ms)
{
#if defined(S6_LOWBAT_NEG_RESTART)
	(void)ms;
	memset(s->below, 0, sizeof(s->below)); // host-test negative control: every transmission starts them again
	s->above = false;
#else
	for (uint8_t i = 1; i <= S6_LOWBAT_LEVELS; i++)
	{
		s->belowAt[i] += ms;
	}
	s->aboveAt += ms;
#endif
}

bool s6LowBatTick(s6LowBat_t *s, uint32_t now, int percent, bool transmitting)
{
	uint32_t passed = (now - s->lastAt);
	bool settled = s6BatRested(&s->rest, now, transmitting);

	s->lastAt = now;
	if (settled == false)
	{
		holdCounts(s, passed);
	}

	if (transmitting)
	{
		s->inTx = true;
		// S6 1.5.2: due while the user talks: now, the voice goes on (spec 5.1, 7b)
#if defined(S6_LOWBAT_NEG_WAITS)
		return false; // negative control: it waits for the end of the transmission
#else
		if ((s->level > 0) && reached(now, s->nextAt))
		{
			s->due = true;
		}
		return s->due;
#endif
	}

	if (s->inTx)
	{
		s->inTx = false;
		s->txSeen = true;
		s->txEndAt = now;
	}

	if (settled)
	{
		uint8_t held = 0;

		for (uint8_t i = 1; i <= S6_LOWBAT_LEVELS; i++)
		{
			if (percent <= (int)LINES[i])
			{
				if (s->below[i] == false)
				{
					s->below[i] = true;
					s->belowAt[i] = now;
				}
				if (reached(now, (s->belowAt[i] + S6_LOWBAT_HOLD_MS)))
				{
					held = i;
				}
			}
			else
			{
				s->below[i] = false;
			}
		}

		if (held > s->level)
		{
			// A deeper level: one beep-beep now, then its interval
			s->level = held;
			s->above = false;
			s->due = true;
			s->nextAt = now + INTERVALS[held];
		}
		else if (s->level > 0)
		{
			if (percent >= ((int)LINES[s->level] + S6_LOWBAT_RECOVER_POINTS))
			{
				if (s->above == false)
				{
					s->above = true;
					s->aboveAt = now;
				}
				else if (reached(now, (s->aboveAt + S6_LOWBAT_RECOVER_MS)))
				{
					// Recovered (a charger, or rest): the level that fits the percent, no beep now
					uint8_t fits = levelFor(percent);

					s->above = false;
					if (fits < s->level)
					{
						s->level = fits;
						s->due = false;
						s->nextAt = now + INTERVALS[fits];
					}
				}
			}
			else
			{
				s->above = false;
			}
		}
	}

	if ((s->level > 0) && (s->due == false) && reached(now, s->nextAt))
	{
		s->due = true;
	}

	if (s->level == 0)
	{
		s->due = false;
	}

	// Not in the first second after a transmission: its own tone sounds then
	if (s->due && s->txSeen && (reached(now, (s->txEndAt + S6_LOWBAT_AFTER_TX_MS)) == false))
	{
		return false;
	}

	return s->due;
}

void s6LowBatPlayed(s6LowBat_t *s, uint32_t now)
{
	s->due = false;
	if (s->level > 0)
	{
		s->nextAt = now + INTERVALS[s->level];
	}
}
