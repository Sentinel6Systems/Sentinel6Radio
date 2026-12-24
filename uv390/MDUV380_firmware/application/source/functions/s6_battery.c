/*
 * S6 1.3.43: the smooth battery percent (see functions/s6_battery.h).
 */
#include "functions/s6_battery.h"

float s6BatteryDeciVolts(uint16_t raw, float coeff, uint8_t calibration)
{
#if defined(S6_BATTERY_NEG_CUT)
	return (float)((int)((float)raw / coeff)) + (float)((int)(calibration & 0x0F) - 5); // host-test negative control: 1.3.42's cut
#else
	return ((float)raw / coeff) + (float)((int)(calibration & 0x0F) - 5);
#endif
}

// S6 1.3.60: the discharge table of battery run 1 (a 2200 mAh stock pack),
// volts in 0.1 V units against percent, straight lines between the points
#if !defined(S6_BATTERY_NEG_LINE)
static const float S6_BAT_TABLE[][2] =
{
	{ 82.5f, 100.0f }, { 82.0f, 96.0f }, { 81.0f, 90.0f }, { 80.0f, 84.0f }, { 79.0f, 78.0f }, { 78.0f, 72.0f },
	{ 77.0f, 67.0f }, { 76.0f, 61.0f }, { 75.0f, 56.0f }, { 74.0f, 49.0f }, { 73.0f, 36.0f }, { 72.0f, 22.0f },
	{ 71.0f, 12.0f }, { 70.0f, 6.0f }, { 69.0f, 0.0f }
};
#endif

float s6BatteryExactPercent(float deciVolts)
{
#if defined(S6_BATTERY_NEG_LINE)
	float p = ((deciVolts - (float)S6_BAT_EMPTY_DECIVOLTS) * 100.0f) / (float)(S6_BAT_FULL_DECIVOLTS - S6_BAT_EMPTY_DECIVOLTS); // host-test negative control: the 6.4-8.2 V line of 1.3.43

	return ((p < 0.0f) ? 0.0f : ((p > 100.0f) ? 100.0f : p));
#else
	const unsigned n = (unsigned)(sizeof(S6_BAT_TABLE) / sizeof(S6_BAT_TABLE[0]));

	if (deciVolts >= S6_BAT_TABLE[0][0])
	{
		return 100.0f;
	}
	for (unsigned i = 1; i < n; i++)
	{
		if (deciVolts >= S6_BAT_TABLE[i][0])
		{
			float v0 = S6_BAT_TABLE[i][0], p0 = S6_BAT_TABLE[i][1];
			float v1 = S6_BAT_TABLE[i - 1][0], p1 = S6_BAT_TABLE[i - 1][1];

			return p0 + (((deciVolts - v0) * (p1 - p0)) / (v1 - v0));
		}
	}
	return 0.0f;
#endif
}

void s6BatShownInit(s6BatShown_t *s)
{
	s->ready = false;
	s->txSeen = false;
	s->txEndAt = 0;
	s->shown = 0;
}

static int roundPercent(float p)
{
	int r = (int)(p + 0.5f);

	return ((r < 0) ? 0 : ((r > 100) ? 100 : r));
}

int s6BatShownTick(s6BatShown_t *s, uint32_t nowMs, float exactPercent, bool transmitting)
{
	if (s->ready == false)
	{
		s->shown = roundPercent(exactPercent);
		s->ready = true;
	}

#if !defined(S6_BATTERY_NEG_NO_FREEZE)
	if (transmitting)
	{
		s->txSeen = true;
		s->txEndAt = nowMs;
		return s->shown;
	}
	if (s->txSeen && ((uint32_t)(nowMs - s->txEndAt) < S6_BAT_TX_SETTLE_MS))
	{
		return s->shown;
	}
#else
	(void)nowMs;
	(void)transmitting;
#endif

#if defined(S6_BATTERY_NEG_NO_HOLD)
	s->shown = roundPercent(exactPercent); // host-test negative control: no hold
#else
	float d = exactPercent - (float)s->shown;

	if ((d >= S6_BAT_HOLD_POINTS) || (d <= -S6_BAT_HOLD_POINTS))
	{
		s->shown = roundPercent(exactPercent);
	}
#endif

	return s->shown;
}

float s6BatAvgStep(s6BatAvgHold_t *h, uint32_t nowMs, float average, float reading, bool transmitting, bool stabilising, float window)
{
	if (transmitting)
	{
		h->txSeen = true;
		h->txEndAt = nowMs;
	}
	if (stabilising)
	{
		return reading;
	}
#if !defined(S6_BATTERY_NEG_AVG_TX)
	if (transmitting || (h->txSeen && ((uint32_t)(nowMs - h->txEndAt) < S6_BAT_TX_SETTLE_MS)))
	{
		return average; // 1.3.64: no reading from a transmission or its 30 s after
	}
#endif
	return ((average * (window - 1.0f)) + reading) / window;
}

#if (defined(S6_BATTERY_NEG_CUT) || defined(S6_BATTERY_NEG_NO_FREEZE) || defined(S6_BATTERY_NEG_NO_HOLD) || defined(S6_BATTERY_NEG_LINE) || defined(S6_BATTERY_NEG_AVG_TX)) && defined(__arm__)
#error "S6_BATTERY_NEG_* are host-test negative controls only"
#endif
