/*
 * S6 1.3.18: zone scan with priority channels. See functions/s6_scan.h.
 * S6 1.3.23: one priority channel, P1 (P2 is gone; its field in the block is not read).
 */
#include <stddef.h>
#include "functions/s6_scan.h"

static bool timeReached(uint32_t now, uint32_t deadline)
{
	return ((int32_t)(now - deadline) >= 0);
}

static uint16_t rd16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (p[1] << 8));
}

void s6ScanZoneConfigFromBlock(const uint8_t *blk, int len, int zoneIndexNumber, s6ScanZoneConfig_t *cfg)
{
	int entry = ((zoneIndexNumber < 0) ? S6_SCAN_BLOCK_ALL_CHANNELS : zoneIndexNumber);

	cfg->p1 = S6_SCAN_PRI_SELECTED;
	cfg->sampleMs = S6_SCAN_SAMPLE_DEFAULT_MS;

	if ((blk == NULL) || (len != S6_SCAN_BLOCK_LEN) || (blk[0] != S6_SCAN_BLOCK_VERSION) ||
			(entry >= S6_SCAN_BLOCK_ENTRIES) || (entry >= blk[1]))
	{
		return;
	}

	const uint8_t *e = blk + 2 + (entry * S6_SCAN_BLOCK_ENTRY_SIZE);
	uint8_t units = e[4];

	cfg->p1 = rd16(e); // e + 2: P2 until 1.3.22, not read (the CPS writes 0xFFFF)

	if ((units != 0) && (units != 0xFF))
	{
		uint32_t ms = (uint32_t)units * S6_SCAN_SAMPLE_UNIT_MS;

		cfg->sampleMs = (uint16_t)((ms < S6_SCAN_SAMPLE_MIN_MS) ? S6_SCAN_SAMPLE_MIN_MS : ms);
	}
}

void s6ScanP1InZone(s6ScanZoneConfig_t *cfg, bool (*isInZone)(int16_t channel))
{
	if ((cfg->p1 != S6_SCAN_PRI_SELECTED) && (cfg->p1 != S6_SCAN_PRI_NONE) && ((cfg->p1 > S6_SCAN_CHANNEL_MAX) || (isInZone((int16_t)cfg->p1) == false)))
	{
		cfg->p1 = S6_SCAN_PRI_SELECTED;
	}
}

static int16_t resolve(uint16_t raw, int16_t selected)
{
	if (raw == S6_SCAN_PRI_SELECTED)
	{
		return selected;
	}

	if ((raw == S6_SCAN_PRI_NONE) || (raw > S6_SCAN_CHANNEL_MAX))
	{
		return 0;
	}

	return (int16_t)raw;
}

static void resolvePriorities(s6Scan_t *s)
{
	int16_t was = s->p1;

	s->p1 = resolve(s->config.p1, s->selected);

	// S6 1.3.30: Skip wins. A skipped channel is not watched as P1, also when P1 is "Selected"
	if ((s->p1 > 0) && (s->isSkipped != NULL) && s->isSkipped(s->p1))
	{
		s->p1 = 0;
	}

	if (s->p1 != was)
	{
		s->p1Looked = false; // another P1: it is looked at next
	}
}

static bool isP1(const s6Scan_t *s, int16_t ch)
{
	return ((ch != 0) && (ch == s->p1));
}

static bool isNuisance(const s6Scan_t *s, int16_t ch)
{
	for (int i = 0; i < s->nuisanceCount; i++)
	{
		if (s->nuisance[i] == ch)
		{
			return true;
		}
	}

	return false;
}

// The next member to look at, from memberPos on (round), or 0 if none is left
static int16_t nextMember(s6Scan_t *s)
{
	for (int n = 0; n < s->memberCount; n++)
	{
		int16_t ch = s->memberAt(s->memberPos);

		s->memberPos = ((s->memberPos + 1) % s->memberCount);

		if ((ch > 0) && (ch != s->p1) && !isNuisance(s, ch))
		{
			return ch;
		}
	}

	return 0;
}

static void setOutput(const s6Scan_t *s, s6ScanOutput_t *out, int16_t tune)
{
	out->tune = tune;
	out->tone = false;

	switch (s->state)
	{
		case S6_SCAN_STATE_OFF:
			out->show = s->selected;
			out->icon = S6_SCAN_ICON_NONE;
			return;
		case S6_SCAN_STATE_LOOK:
		case S6_SCAN_STATE_CONFIRM:
		case S6_SCAN_STATE_TX:
			out->show = s->selected;
			break;
		default: // stopped on 'home'; a sample does not change the screen
			out->show = s->home;
			break;
	}

	out->icon = (((s->state == S6_SCAN_STATE_CALL) && isP1(s, s->home)) ? S6_SCAN_ICON_P1 : S6_SCAN_ICON_SCAN);
}

static void stopOn(s6Scan_t *s, uint32_t now, int16_t ch, s6ScanOutput_t *out, int16_t tune);

// A signal was heard, or the receiver is back on a call: the wait for the audio begins
static void waitStart(s6Scan_t *s, uint32_t now, int16_t ch)
{
	s->confirmStart = now;
	s->confirmDigital = ((s->isDigital != NULL) && s->isDigital(ch));
	s->confirmCallMs = (((s->isSpdr != NULL) && s->isSpdr(ch)) ? S6_SCAN_CONFIRM_SPDR_MS : S6_SCAN_CONFIRM_CALL_MS);
	s->signalAt = now;
	s->colorCodeSeen = false;
	s->cannotPlay = false;
}

// S6 1.5.2 (spec 7): the wait for the audio is over without a call.
// FM: 500 ms for the tone. DMR and SPDR: the signal is gone (a gap of direct mode is not), or no Color Code of the
// channel after 700 ms, or no call after 1.5 s, SPDR 1.9 s (a call joined in the middle, with a key), or it is known that it is not played.
static bool waitOver(s6Scan_t *s, uint32_t now, const s6ScanHeard_t *heard)
{
	uint32_t elapsed = (now - s->confirmStart);

	if (s->confirmDigital == false)
	{
		return (elapsed >= S6_SCAN_CONFIRM_MS);
	}

	if (heard->carrier || heard->colorCode)
	{
		s->signalAt = now;
	}
	s->colorCodeSeen = (s->colorCodeSeen || heard->colorCode);

	if (heard->cannotPlay && (s->cannotPlay == false))
	{
		s->cannotPlaySince = now;
	}
	s->cannotPlay = heard->cannotPlay;

	return (((uint32_t)(now - s->signalAt) > S6_SCAN_SIGNAL_KEEP_MS) ||
			(elapsed >= (s->colorCodeSeen ? s->confirmCallMs : S6_SCAN_CONFIRM_CC_MS)) ||
			(s->cannotPlay && ((uint32_t)(now - s->cannotPlaySince) >= S6_SCAN_CANNOT_PLAY_MS)));
}

bool s6ScanWantsSignal(const s6Scan_t *s)
{
	return ((s->state == S6_SCAN_STATE_LOOK) || (s->state == S6_SCAN_STATE_SAMPLE_LOOK) ||
			(s->state == S6_SCAN_STATE_CONFIRM) || (s->state == S6_SCAN_STATE_SAMPLE_CONFIRM) ||
			((s->state == S6_SCAN_STATE_CALL) && s->callReturning));
}

// S6 1.5.2: the receiver has just come back to a call: the squelch, the tone or the sync needs a moment to open again
static void waitForCall(s6Scan_t *s, uint32_t now, int16_t ch)
{
	s->callReturning = true;
	waitStart(s, now, ch);
}

static int16_t tuneTo(s6Scan_t *s, int16_t ch)
{
	if (s->tuned == ch)
	{
		return 0;
	}

	s->tuned = ch;
	return ch;
}

// Starts the next look. S6 1.5.2 (spec 7): P1 first, then the members in their order; P1 again after 4 other
// channels, or when 1 s has passed since the end of the last look at it (from the end, so that a P1 with a signal that
// never opens leaves time for the others). After a look that found such a signal, only the 1 s counts, until P1 is quiet.
static int16_t lookNext(s6Scan_t *s, uint32_t now)
{
	int16_t ch = 0;

	if (((s->state == S6_SCAN_STATE_LOOK) || (s->state == S6_SCAN_STATE_CONFIRM)) && isP1(s, s->tuned))
	{
		s->p1Looked = true;
		s->p1LookedAt = now;
		s->p1Since = 0;
		s->p1Busy = (s->state == S6_SCAN_STATE_CONFIRM);
	}

	if ((s->p1 == 0) || (s->p1Looked && (s->p1Busy || (s->p1Since < S6_SCAN_P1_EVERY_CHANNELS)) &&
			((uint32_t)(now - s->p1LookedAt) < S6_SCAN_P1_EVERY_MS)))
	{
		ch = nextMember(s);
		s->p1Since++;
	}

	if (ch == 0)
	{
		ch = ((s->p1 > 0) ? s->p1 : s->selected); // P1's turn, or no other channel is left (every one deleted from the scan)
	}

	s->state = S6_SCAN_STATE_LOOK;
	s->home = 0;
	s->deadline = now + s->lookMs(ch);
	return tuneTo(s, ch);
}

static void addHigher(s6Scan_t *s, int16_t ch)
{
	if ((s->sameFrequency != NULL) && (s->heardOnFrequency != NULL) && s->sameFrequency(s->home, ch))
	{
		s->watchList[s->watchCount++] = ch;   // seen without leaving 'home'
	}
	else
	{
		s->sampleList[s->sampleCount++] = ch; // needs a short retune
	}
}

// P1, to watch or sample while stopped on another channel
static void buildSampleList(s6Scan_t *s)
{
	s->sampleCount = 0;
	s->watchCount = 0;
	if ((s->p1 > 0) && (s->p1 != s->home))
	{
		addHigher(s, s->p1);
	}
}

// A watched P1 has a call: switch to it at once (no retune was needed to hear it; the channel is loaded now)
static bool watchedTakesOver(s6Scan_t *s, uint32_t now, s6ScanOutput_t *out)
{
	for (int i = 0; i < s->watchCount; i++)
	{
		int16_t ch = s->watchList[i];

		if (s->heardOnFrequency(ch))
		{
			s->tuned = ch;
			stopOn(s, now, ch, out, ch);
			waitForCall(s, now, ch);
			return true;
		}
	}

	return false;
}

static void stopOn(s6Scan_t *s, uint32_t now, int16_t ch, s6ScanOutput_t *out, int16_t tune)
{
	bool samePlace = ((s->home == ch) && ((s->state == S6_SCAN_STATE_HOLD) || (s->state == S6_SCAN_STATE_CALL)));

	s->home = ch;
	s->state = S6_SCAN_STATE_CALL;
	s->callReturning = false;
	buildSampleList(s);
	if (!samePlace)
	{
		s->sampleDeadline = now + s->config.sampleMs;
	}

	setOutput(s, out, tune);
	// The priority tone: a call found on P1 by the scan (not one that goes on where the radio already was)
	out->tone = (!samePlace && isP1(s, ch));
}

static uint32_t holdTime(const s6Scan_t *s, int16_t ch)
{
	return (((ch == s->selected) || isP1(s, ch)) ? S6_SCAN_HOLD_PRIORITY_MS : S6_SCAN_HOLD_OTHER_MS);
}

bool s6ScanStart(s6Scan_t *s, uint32_t nowMs, int16_t selected, s6ScanOutput_t *out)
{
	s->selected = selected;
	resolvePriorities(s);
	s->cooldown = false;
	s->callReturning = false;
	s->nuisanceCount = 0;
	s->nuisanceNext = 0;
	s->p1Looked = false;
	s->memberPos = 0;
	s->home = 0;
	s->tuned = selected; // the radio is on the selected channel when the scan starts
	s->sampleCount = 0;
	s->watchCount = 0;

	int16_t first = 0;

	for (int i = 0; (i < s->memberCount) && (first == 0); i++)
	{
		int16_t ch = s->memberAt(i);

		if ((ch > 0) && (ch != s->p1))
		{
			first = ch;
		}
	}

	if (first == 0)
	{
		// Only P1 (or nothing): there is nothing to scan
		s->state = S6_SCAN_STATE_OFF;
		setOutput(s, out, 0);
		return false;
	}

	int16_t tune = lookNext(s, nowMs);

	setOutput(s, out, tune);
	return true;
}

void s6ScanStop(s6Scan_t *s)
{
	s->state = S6_SCAN_STATE_OFF;
	s->nuisanceCount = 0;
}

static void sampleStartOrReturn(s6Scan_t *s, uint32_t now, s6ScanOutput_t *out)
{
	// Next priority channel of the list, or back to 'home'
	if (s->sampleIndex < s->sampleCount)
	{
		int16_t ch = s->sampleList[s->sampleIndex++];

		s->state = S6_SCAN_STATE_SAMPLE_LOOK;
		s->deadline = now + ((s->sampleLookMs != NULL) ? s->sampleLookMs(ch) : s->lookMs(ch));
		setOutput(s, out, tuneTo(s, ch));
		return;
	}

	s->state = s->sampleReturnState;
	s->sampleDeadline = now + s->config.sampleMs;
	if (s->state == S6_SCAN_STATE_CALL)
	{
		waitForCall(s, now, s->home);
	}
	setOutput(s, out, tuneTo(s, s->home));
}

void s6ScanTick(s6Scan_t *s, uint32_t now, const s6ScanHeard_t *heard, s6ScanOutput_t *out)
{
	bool carrier = heard->carrier;
	bool open = heard->open;

	switch (s->state)
	{
		case S6_SCAN_STATE_OFF:
		case S6_SCAN_STATE_TX:
			setOutput(s, out, 0);
			return;

		case S6_SCAN_STATE_LOOK:
			if (open)
			{
				stopOn(s, now, s->tuned, out, 0);
				return;
			}

			if (carrier)
			{
				s->state = S6_SCAN_STATE_CONFIRM;
				waitStart(s, now, s->tuned);
				setOutput(s, out, 0);
				return;
			}

			setOutput(s, out, (timeReached(now, s->deadline) ? lookNext(s, now) : 0));
			return;

		case S6_SCAN_STATE_CONFIRM:
			if (open)
			{
				stopOn(s, now, s->tuned, out, 0);
				return;
			}

			setOutput(s, out, (waitOver(s, now, heard) ? lookNext(s, now) : 0));
			return;

		case S6_SCAN_STATE_CALL:
		case S6_SCAN_STATE_HOLD:
			if (watchedTakesOver(s, now, out))
			{
				return;
			}

			// S6 1.5.2: back from a look at P1, the call counts as going on until its audio has had the time to open
			if (s->callReturning)
			{
				if ((s->state == S6_SCAN_STATE_CALL) && (open == false) && (waitOver(s, now, heard) == false))
				{
					setOutput(s, out, 0);
					return;
				}
				s->callReturning = false;
			}

			if ((s->sampleCount > 0) && timeReached(now, s->sampleDeadline))
			{
				s->sampleReturnState = s->state;
				s->sampleIndex = 0;
				sampleStartOrReturn(s, now, out);
				return;
			}

			if (s->state == S6_SCAN_STATE_CALL)
			{
				if (!open)
				{
					s->state = S6_SCAN_STATE_HOLD;
					s->holdDeadline = now + holdTime(s, s->home);
					s->cooldown = true; // S6 1.5.2: after a call on any channel
					s->cooldownP1 = isP1(s, s->home);
					s->cooldownMs = holdTime(s, s->home);
				}

				setOutput(s, out, 0);
				return;
			}

			// HOLD
			if (open)
			{
				stopOn(s, now, s->home, out, 0); // the call goes on (or a reply): no tone, a new hold after it
				return;
			}

			if (timeReached(now, s->holdDeadline))
			{
				int16_t tune = lookNext(s, now); // back to scanning: the screen shows the selected channel again

				setOutput(s, out, tune);
				return;
			}

			setOutput(s, out, 0);
			return;

		case S6_SCAN_STATE_SAMPLE_LOOK:
			if (open)
			{
				stopOn(s, now, s->tuned, out, 0);
				return;
			}

			if (carrier)
			{
				s->state = S6_SCAN_STATE_SAMPLE_CONFIRM;
				waitStart(s, now, s->tuned);
				setOutput(s, out, 0);
				return;
			}

			if (timeReached(now, s->deadline))
			{
				sampleStartOrReturn(s, now, out);
				return;
			}

			setOutput(s, out, 0);
			return;

		case S6_SCAN_STATE_SAMPLE_CONFIRM:
			if (open)
			{
				stopOn(s, now, s->tuned, out, 0);
				return;
			}

			if (waitOver(s, now, heard))
			{
				sampleStartOrReturn(s, now, out);
				return;
			}

			setOutput(s, out, 0);
			return;
	}
}

void s6ScanPtt(s6Scan_t *s, uint32_t now, bool down, s6ScanOutput_t *out)
{
	if (s->state == S6_SCAN_STATE_OFF)
	{
		setOutput(s, out, 0);
		return;
	}

	if (down)
	{
		s->state = S6_SCAN_STATE_TX;
		s->home = s->selected;
		setOutput(s, out, tuneTo(s, s->selected));
		return;
	}

	if (s->state == S6_SCAN_STATE_TX)
	{
		// After the transmission: 5 s on the selected channel (a reply opens a call there)
		s->home = s->selected;
		s->state = S6_SCAN_STATE_HOLD;
		s->cooldown = false; // no cooldown bar after a transmission
		buildSampleList(s);
		s->sampleDeadline = now + s->config.sampleMs;
		s->holdDeadline = now + S6_SCAN_HOLD_PRIORITY_MS;
	}

	setOutput(s, out, 0);
}

void s6ScanSetSelected(s6Scan_t *s, uint32_t now, int16_t selected, s6ScanOutput_t *out)
{
	(void)now;
	s->selected = selected;
	resolvePriorities(s);

	if ((s->state == S6_SCAN_STATE_CALL) || (s->state == S6_SCAN_STATE_HOLD))
	{
		buildSampleList(s);
	}

	setOutput(s, out, 0);
}

void s6ScanSkipCheck(s6Scan_t *s, uint32_t now, s6ScanOutput_t *out)
{
	int16_t p1Was = s->p1;
	bool stopped = ((s->state == S6_SCAN_STATE_CALL) || (s->state == S6_SCAN_STATE_HOLD));
	bool looking = ((s->state == S6_SCAN_STATE_LOOK) || (s->state == S6_SCAN_STATE_CONFIRM));

	if (s->state == S6_SCAN_STATE_OFF)
	{
		return;
	}

	resolvePriorities(s);

	if ((s->isSkipped != NULL) && ((stopped && (s->home > 0) && s->isSkipped(s->home)) ||
			(looking && (s->tuned > 0) && s->isSkipped(s->tuned))))
	{
		s->cooldown = false;
		setOutput(s, out, lookNext(s, now)); // as at the end of a hold: the screen shows the selected channel again
		return;
	}

	if (stopped && (s->p1 != p1Was))
	{
		buildSampleList(s);
	}

	setOutput(s, out, 0);
}

bool s6ScanCallInProgress(const s6Scan_t *s)
{
	return ((s->state == S6_SCAN_STATE_CALL) ||
			(((s->state == S6_SCAN_STATE_SAMPLE_LOOK) || (s->state == S6_SCAN_STATE_SAMPLE_CONFIRM)) &&
					(s->sampleReturnState == S6_SCAN_STATE_CALL)));
}

void s6ScanUserPause(s6Scan_t *s, uint32_t now, int16_t ch, uint32_t ms, s6ScanOutput_t *out)
{
	if ((s->state == S6_SCAN_STATE_OFF) || (s->state == S6_SCAN_STATE_TX) || (ch <= 0) || s6ScanCallInProgress(s))
	{
		setOutput(s, out, 0);
		return;
	}

	bool sampling = ((s->state == S6_SCAN_STATE_SAMPLE_LOOK) || (s->state == S6_SCAN_STATE_SAMPLE_CONFIRM));

	if ((s->home == ch) && ((s->state == S6_SCAN_STATE_HOLD) || sampling))
	{
		// Already held there: at least ms more (a sample under way goes back there); the knob or a key: no cooldown bar
		s->cooldown = false;
		if ((int32_t)(s->holdDeadline - (now + ms)) < 0)
		{
			s->holdDeadline = now + ms;
		}
		setOutput(s, out, 0);
		return;
	}

	s->home = ch;
	s->state = S6_SCAN_STATE_HOLD;
	s->cooldown = false;
	buildSampleList(s);
	s->sampleDeadline = now + s->config.sampleMs;
	s->holdDeadline = now + ms;
	setOutput(s, out, tuneTo(s, ch));
}

bool s6ScanNuisanceDelete(s6Scan_t *s, uint32_t now, s6ScanOutput_t *out)
{
	int16_t ch = s->home;

	if (((s->state != S6_SCAN_STATE_CALL) && (s->state != S6_SCAN_STATE_HOLD)) ||
			(ch == 0) || (ch == s->selected) || isP1(s, ch))
	{
		setOutput(s, out, 0);
		return false;
	}

	if (!isNuisance(s, ch))
	{
		s->nuisance[s->nuisanceNext] = ch;
		s->nuisanceNext = ((s->nuisanceNext + 1) % S6_SCAN_MAX_NUISANCE);
		if (s->nuisanceCount < S6_SCAN_MAX_NUISANCE)
		{
			s->nuisanceCount++;
		}
	}

	int16_t tune = lookNext(s, now);

	setOutput(s, out, tune);
	return true;
}

bool s6ScanListHas(const int16_t *list, int count, int16_t ch)
{
	if (ch <= 0)
	{
		return false;
	}

	for (int i = 0; ((i < count) && (i < S6_SCAN_MAX_NUISANCE)); i++)
	{
		if (list[i] == ch)
		{
			return true;
		}
	}

	return false;
}

int s6ScanListRemove(int16_t *list, int count, int *next, int16_t ch)
{
	int16_t ordered[S6_SCAN_MAX_NUISANCE];
	int kept = 0;

	if (count > S6_SCAN_MAX_NUISANCE)
	{
		count = S6_SCAN_MAX_NUISANCE;
	}

	// Oldest first: a full ring starts at *next
	for (int i = 0; i < count; i++)
	{
		int16_t c = list[(count < S6_SCAN_MAX_NUISANCE) ? i : ((*next + i) % S6_SCAN_MAX_NUISANCE)];

		if (c != ch)
		{
			ordered[kept++] = c;
		}
	}

	for (int i = 0; i < S6_SCAN_MAX_NUISANCE; i++)
	{
		list[i] = ((i < kept) ? ordered[i] : 0);
	}

	*next = (kept % S6_SCAN_MAX_NUISANCE);
	return kept;
}

static bool canPlay(const s6ScanPlays_t *channel, const s6ScanCallIs_t *call)
{
	if (channel->spdr != call->spdr)
	{
		return false;
	}
	if (call->spdr)
	{
		return (channel->key != 0); // an SPDR call always has a key
	}
	return (call->encrypted ? ((channel->key != 0) && ((call->key == 0) || (call->key == channel->key))) : (call->clear && (channel->named == false)));
}

bool s6ScanP1CanTake(const s6ScanPlays_t *home, const s6ScanPlays_t *p1, const s6ScanCallIs_t *call)
{
	bool right = (home->spdr == call->spdr);

	if (right && call->heard && (call->forOther == false))
	{
		return false;
	}
	// 'home' may still open it (a late entry, a key check): only when it is known that it cannot
	return (canPlay(p1, call) && ((canPlay(home, call) == false) || call->forOther || (right && call->otherKey)));
}

bool s6ScanMayPeek(bool sameBand, bool dmrSimplex)
{
	return (sameBand && (dmrSimplex == false));
}

uint8_t s6ScanPeekSql(bool digital, uint8_t channelSql)
{
	return (digital ? 0U : channelSql);
}

bool s6ScanCallLightAllowed(const s6Scan_t *s)
{
	return ((s->state == S6_SCAN_STATE_OFF) || isP1(s, s->tuned));
}

int16_t s6ScanCooldown(const s6Scan_t *s, uint32_t nowMs)
{
	// S6 1.3.23: full during a call. S6 1.5.2 (spec 7): on every channel, also while P1 is looked at
	if (s6ScanCallInProgress(s))
	{
		return 1000;
	}

	bool sampling = ((s->state == S6_SCAN_STATE_SAMPLE_LOOK) || (s->state == S6_SCAN_STATE_SAMPLE_CONFIRM));

	if ((s->cooldown == false) || (s->cooldownMs == 0) ||
			((s->state != S6_SCAN_STATE_HOLD) && ((sampling == false) || (s->sampleReturnState != S6_SCAN_STATE_HOLD))))
	{
		return -1;
	}

	int32_t left = (int32_t)(s->holdDeadline - nowMs);

	if (left <= 0)
	{
		return 0;
	}

	if ((uint32_t)left >= s->cooldownMs)
	{
		return 1000;
	}

	return (int16_t)(((uint32_t)left * 1000U) / s->cooldownMs);
}

bool s6ScanHoldsLight(const s6Scan_t *s, uint32_t nowMs)
{
	return ((s6ScanCooldown(s, nowMs) >= 0) && (s6ScanCallInProgress(s) ? isP1(s, s->home) : s->cooldownP1));
}

bool s6ScanGreenLight(const s6Scan_t *s, bool receiving)
{
	switch (s->state)
	{
		case S6_SCAN_STATE_OFF:
		case S6_SCAN_STATE_TX:
			return receiving;
		case S6_SCAN_STATE_CALL:
			return (receiving || s->callReturning);
		default:
			return s6ScanCallInProgress(s); // a look at P1 during a call leaves it on; searching and the hold: off
	}
}
