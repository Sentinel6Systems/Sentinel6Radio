/*
 * S6 1.3.62: Last Heard, the pure part (include/functions/s6_lastheard.h). No hardware: host-tested.
 * Negative controls for the host test: S6_LH_NEG_DUPLICATES (a caller heard again
 * gets a second row), S6_LH_NEG_KEEP_POS (a new call keeps the old position), S6_LH_NEG_TRUST_RTC (an entry from
 * before power-on shows an age from an unchecked clock), S6_LH_NEG_NO_DROP (nothing drops after 30 days),
 * S6_LH_NEG_NO_CRC (a snapshot is taken without its CRC check).
 */
#include <string.h>
#include <stdio.h>
#include "functions/s6_lastheard.h"

#if defined(__arm__) && (defined(S6_LH_NEG_DUPLICATES) || defined(S6_LH_NEG_KEEP_POS) || defined(S6_LH_NEG_TRUST_RTC) || \
		defined(S6_LH_NEG_NO_DROP) || defined(S6_LH_NEG_NO_CRC))
#error "S6_LH_NEG_* are host test negative controls only"
#endif

static void s6LhCopy(char *dst, const char *src, int len)
{
	int i = 0;

	if (src != NULL)
	{
		for (; (i < len) && (src[i] != 0); i++)
		{
			dst[i] = src[i];
		}
	}
	for (; i <= len; i++)
	{
		dst[i] = 0;
	}
}

void s6LhInit(s6Lh_t *lh)
{
	memset(lh, 0, sizeof(*lh));
	lh->slot = -1;
	lh->clockTrue = (S6_LH_RTC_KEEPS_TIME != 0);
}

void s6LhClear(s6Lh_t *lh)
{
	bool clockTrue = lh->clockTrue;
	uint32_t seq = lh->seq;

	s6LhInit(lh);
	lh->clockTrue = clockTrue;
	lh->seq = seq;
}

// Moves entry i to the top (index 0)
static void s6LhToTop(s6Lh_t *lh, int i)
{
	s6LhEntry_t t = lh->e[i];

	memmove(&lh->e[1], &lh->e[0], (size_t)i * sizeof(s6LhEntry_t));
	lh->e[0] = t;
}

void s6LhHeard(s6Lh_t *lh, uint32_t now, uint32_t rtcNow, uint32_t id, s6LhKind_t kind, bool privateCall,
		const char *name, const char *chan)
{
	int i = -1;
	bool sameCall = false;

	id &= 0xFFFFFFU;
#if !defined(S6_LH_NEG_DUPLICATES)
	for (int k = 0; k < lh->count; k++)
	{
		if (lh->e[k].id == id)
		{
			i = k;
			break;
		}
	}
#endif
	if (i < 0)
	{
		if (lh->count < S6_LH_MAX)
		{
			lh->count++;
		}
		i = lh->count - 1; // a new caller takes the last row (the oldest goes when the list is full)
		memset(&lh->e[i], 0, sizeof(s6LhEntry_t));
	}
	else
	{
		sameCall = ((i == 0) && (lh->e[0].flags & S6_LH_F_SESSION) && ((uint32_t)(now - lh->e[0].heardTick) <= S6_LH_SAME_CALL_MS));
	}
	s6LhToTop(lh, i);

	s6LhEntry_t *e = &lh->e[0];
	uint8_t keep = (uint8_t)(sameCall ? (e->flags & S6_LH_F_POS) : 0U);
#if defined(S6_LH_NEG_KEEP_POS)
	keep = (uint8_t)(e->flags & S6_LH_F_POS);
#endif
	e->id = id;
	e->heardTick = now;
	e->heardRtc = rtcNow;
	e->flags = (uint8_t)(((uint8_t)kind & S6_LH_F_KIND) | keep | S6_LH_F_SESSION | (privateCall ? S6_LH_F_PRIVATE : 0U) |
			(lh->clockTrue ? S6_LH_F_TIMETRUE : 0U));
	s6LhCopy(e->name, name, S6_LH_NAME_LEN);
	s6LhCopy(e->chan, chan, S6_LH_CHAN_LEN);
	lh->dirty = true;
}

static int32_t s6LhE7(double deg)
{
	double v = deg * 10000000.0;
	return (int32_t)((v < 0.0) ? (v - 0.5) : (v + 0.5));
}

void s6LhPosition(s6Lh_t *lh, uint32_t now, uint32_t id, double latDeg, double lonDeg)
{
	if ((lh->count == 0) || (lh->e[0].id != (id & 0xFFFFFFU)) || ((lh->e[0].flags & S6_LH_F_SESSION) == 0) ||
			((uint32_t)(now - lh->e[0].heardTick) > S6_LH_SAME_CALL_MS))
	{
		return; // only for the call going on now
	}
	if ((latDeg != latDeg) || (lonDeg != lonDeg) || (latDeg < -90.0) || (latDeg > 90.0) || (lonDeg < -180.0) || (lonDeg > 180.0))
	{
		return; // NaN or out of range: no position
	}
	lh->e[0].lat = s6LhE7(latDeg);
	lh->e[0].lon = s6LhE7(lonDeg);
	lh->e[0].flags |= S6_LH_F_POS;
	lh->dirty = true;
}

void s6LhDropCall(s6Lh_t *lh, uint32_t now, uint32_t id)
{
	if ((lh->count == 0) || (lh->e[0].id != (id & 0xFFFFFFU)) || ((lh->e[0].flags & S6_LH_F_SESSION) == 0) ||
			((uint32_t)(now - lh->e[0].heardTick) > S6_LH_SAME_CALL_MS))
	{
		return;
	}
	memmove(&lh->e[0], &lh->e[1], (size_t)(lh->count - 1) * sizeof(s6LhEntry_t));
	lh->count--;
	memset(&lh->e[lh->count], 0, sizeof(s6LhEntry_t));
	lh->dirty = true;
}

void s6LhClockTrue(s6Lh_t *lh, uint32_t now, uint32_t rtcNow)
{
	for (int i = 0; i < lh->count; i++)
	{
		s6LhEntry_t *e = &lh->e[i];

		if (e->flags & S6_LH_F_SESSION)
		{
			e->heardRtc = rtcNow - ((uint32_t)(now - e->heardTick) / 1000U);
			e->flags |= S6_LH_F_TIMETRUE;
		}
	}
	if (lh->clockTrue == false)
	{
		lh->dirty = (lh->dirty || (lh->count > 0));
	}
	lh->clockTrue = true;
}

bool s6LhAge(const s6Lh_t *lh, int i, uint32_t now, uint32_t rtcNow, uint32_t *secs)
{
	if ((i < 0) || (i >= lh->count))
	{
		return false;
	}
	const s6LhEntry_t *e = &lh->e[i];

	if (e->flags & S6_LH_F_SESSION)
	{
		*secs = (uint32_t)(now - e->heardTick) / 1000U;
		return true;
	}
#if defined(S6_LH_NEG_TRUST_RTC)
	if (rtcNow >= e->heardRtc)
#else
	if ((e->flags & S6_LH_F_TIMETRUE) && lh->clockTrue && (rtcNow >= e->heardRtc))
#endif
	{
		*secs = rtcNow - e->heardRtc;
		return true;
	}
	return false;
}

bool s6LhExpire(s6Lh_t *lh, uint32_t now, uint32_t rtcNow)
{
	bool any = false;
#if !defined(S6_LH_NEG_NO_DROP)
	int j = 0;

	for (int i = 0; i < lh->count; i++)
	{
		uint32_t a;

		if (s6LhAge(lh, i, now, rtcNow, &a) && (a > S6_LH_DROP_SECS))
		{
			any = true;
			continue;
		}
		if (j != i)
		{
			lh->e[j] = lh->e[i];
		}
		j++;
	}
	lh->count = (uint8_t)j;
	lh->dirty = (lh->dirty || any);
#else
	(void)lh; (void)now; (void)rtcNow;
#endif
	return any;
}

void s6LhAgeText(uint32_t secs, char *out, int outSize)
{
	if (secs < 60U)
	{
		snprintf(out, (size_t)outSize, "%u s", (unsigned)secs);
	}
	else if (secs < 3600U)
	{
		snprintf(out, (size_t)outSize, "%u min", (unsigned)(secs / 60U));
	}
	else if (secs < 86400U)
	{
		snprintf(out, (size_t)outSize, "%u h", (unsigned)(secs / 3600U));
	}
	else
	{
		uint32_t d = secs / 86400U;
		snprintf(out, (size_t)outSize, "%u d", (unsigned)((d > 30U) ? 30U : d));
	}
}

static uint32_t s6LhCrcRun(uint32_t c, const uint8_t *p, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++)
	{
		c ^= p[i];
		for (int k = 0; k < 8; k++)
		{
			c = ((c & 1U) ? ((c >> 1) ^ 0xEDB88320U) : (c >> 1));
		}
	}
	return c;
}

uint32_t s6LhCrc32(const uint8_t *p, uint32_t n)
{
	return ~s6LhCrcRun(0xFFFFFFFFU, p, n);
}

// The snapshot's CRC-32: the header's first 12 bytes, then the records (bytes 12-15 hold the CRC)
static uint32_t s6LhSnapCrc(const uint8_t *buf, uint8_t count)
{
	uint32_t c = s6LhCrcRun(0xFFFFFFFFU, buf, 12U);
	return ~s6LhCrcRun(c, &buf[S6_LH_HDR_SIZE], (uint32_t)count * S6_LH_REC_SIZE);
}

static void s6LhPut32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t s6LhGet32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Header: "S6LH", version 1, count, 0, 0, seq (4), CRC-32 (4) of the header's first 12 bytes and then the records.
// Record (48): id 3, flags 1, heardRtc 4, lat 4, lon 4, name 16, chan 16.
void s6LhSnapMake(s6Lh_t *lh, uint32_t now, uint32_t rtcNow, uint32_t seq, uint8_t *buf)
{
	memset(buf, 0xFF, S6_LH_SNAP_SIZE);
	memcpy(buf, "S6LH", 4);
	buf[4] = 1U;
	buf[5] = lh->count;
	buf[6] = 0U;
	buf[7] = 0U;
	s6LhPut32(&buf[8], seq);
	for (int i = 0; i < lh->count; i++)
	{
		s6LhEntry_t *e = &lh->e[i];
		uint8_t *r = &buf[S6_LH_HDR_SIZE + ((uint32_t)i * S6_LH_REC_SIZE)];
		uint32_t heard = e->heardRtc;

		if (e->flags & S6_LH_F_SESSION)
		{
			heard = rtcNow - ((uint32_t)(now - e->heardTick) / 1000U);
		}
		r[0] = (uint8_t)e->id; r[1] = (uint8_t)(e->id >> 8); r[2] = (uint8_t)(e->id >> 16);
		r[3] = (uint8_t)(e->flags & (uint8_t)~S6_LH_F_SESSION);
		s6LhPut32(&r[4], heard);
		s6LhPut32(&r[8], (uint32_t)e->lat);
		s6LhPut32(&r[12], (uint32_t)e->lon);
		memcpy(&r[16], e->name, S6_LH_NAME_LEN);
		memcpy(&r[32], e->chan, S6_LH_CHAN_LEN);
	}
	s6LhPut32(&buf[12], s6LhSnapCrc(buf, lh->count));
	lh->seq = seq;
}

bool s6LhSnapCheck(const uint8_t *buf, uint32_t *seq)
{
	if ((memcmp(buf, "S6LH", 4) != 0) || (buf[4] != 1U) || (buf[5] > S6_LH_MAX))
	{
		return false;
	}
#if !defined(S6_LH_NEG_NO_CRC)
	if (s6LhSnapCrc(buf, buf[5]) != s6LhGet32(&buf[12]))
	{
		return false;
	}
#endif
	*seq = s6LhGet32(&buf[8]);
	return true;
}

void s6LhSnapLoad(s6Lh_t *lh, const uint8_t *buf)
{
	bool clockTrue = lh->clockTrue;

	s6LhInit(lh);
	lh->clockTrue = clockTrue;
	lh->count = buf[5];
	lh->seq = s6LhGet32(&buf[8]);
	for (int i = 0; i < lh->count; i++)
	{
		s6LhEntry_t *e = &lh->e[i];
		const uint8_t *r = &buf[S6_LH_HDR_SIZE + ((uint32_t)i * S6_LH_REC_SIZE)];

		e->id = (uint32_t)r[0] | ((uint32_t)r[1] << 8) | ((uint32_t)r[2] << 16);
		e->flags = (uint8_t)(r[3] & (uint8_t)~S6_LH_F_SESSION);
		e->heardRtc = s6LhGet32(&r[4]);
		e->lat = (int32_t)s6LhGet32(&r[8]);
		e->lon = (int32_t)s6LhGet32(&r[12]);
		memcpy(e->name, &r[16], S6_LH_NAME_LEN);
		e->name[S6_LH_NAME_LEN] = 0;
		memcpy(e->chan, &r[32], S6_LH_CHAN_LEN);
		e->chan[S6_LH_CHAN_LEN] = 0;
	}
}

int s6LhNewestSlot(const uint32_t *seqs, const bool *valid, int n)
{
	int best = -1;

	for (int i = 0; i < n; i++)
	{
		if (valid[i] && ((best < 0) || ((int32_t)(seqs[i] - seqs[best]) > 0)))
		{
			best = i;
		}
	}
	return best;
}

int s6LhRingLoad(s6Lh_t *lh, bool (*read)(int slot, uint8_t *buf, void *ctx), void *ctx, uint8_t *buf)
{
	uint32_t seqs[S6_LH_SLOTS];
	bool valid[S6_LH_SLOTS];
	uint32_t seq = 0U;
	int best;

	for (int slot = 0; slot < (int)S6_LH_SLOTS; slot++)
	{
		seqs[slot] = 0U;
		valid[slot] = (read(slot, buf, ctx) && s6LhSnapCheck(buf, &seqs[slot]));
	}
	best = s6LhNewestSlot(seqs, valid, (int)S6_LH_SLOTS);
	if ((best >= 0) && read(best, buf, ctx) && s6LhSnapCheck(buf, &seq) && (seq == seqs[best]))
	{
		s6LhSnapLoad(lh, buf);
		lh->slot = (int8_t)best;
		return best;
	}
	return -1;
}
