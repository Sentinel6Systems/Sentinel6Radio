#include "functions/s6_ptt.h"

s6PttRekey_t s6PttRekey;
s6PttDeny_t s6PttDeny;
s6PttHold_t s6PttHold;

void s6PttHoldStart(s6PttHold_t *h)
{
	h->releasing = false;
	h->upSince = 0;
}

bool s6PttHoldTick(s6PttHold_t *h, uint32_t now, bool pttDown, bool enabled)
{
	if ((enabled == false) || pttDown)
	{
		h->releasing = false;
		return false;
	}
	if (h->releasing == false)
	{
		h->releasing = true;
		h->upSince = now;
	}
	if ((now - h->upSince) < S6_PTT_HOLD_MS)
	{
		return true;
	}
	h->releasing = false; // the release lasted: the call ends as before
	return false;
}

void s6PttRekeyTxStart(s6PttRekey_t *r)
{
	r->released = false;
	r->pressedAgain = false;
	r->pending = false;
}

bool s6PttRekeyTxTick(s6PttRekey_t *r, bool pttDown)
{
	if (pttDown == false)
	{
		r->released = true;
		r->pressedAgain = false;
	}
	else if (r->released)
	{
		r->pressedAgain = true;
	}

	return (pttDown && r->released);
}

void s6PttRekeyTxEnded(s6PttRekey_t *r)
{
	r->pending = r->pressedAgain;
	r->spent = (r->released == false);
	r->released = false;
	r->pressedAgain = false;
}

bool s6PttRekeyTake(s6PttRekey_t *r, bool pttDown)
{
	bool take = (r->pending && pttDown);

	r->pending = false;
	return take;
}

void s6PttSpend(s6PttRekey_t *r)
{
	r->spent = true;
}

bool s6PttSpentTick(s6PttRekey_t *r, bool pttDown)
{
	if (pttDown == false)
	{
		r->spent = false;
	}
	return r->spent;
}

void s6PttKeyUpAsk(s6PttRekey_t *r)
{
	r->asked = true;
}

bool s6PttKeyUpTake(s6PttRekey_t *r)
{
	bool asked = r->asked;

	r->asked = false;
	return asked;
}

void s6PttDenyRefused(s6PttDeny_t *d, uint32_t now)
{
	if (d->sounding == false)
	{
		d->sounding = true;
		d->startedAt = now;
		d->noteAt = 0xFFFFFFFFU; // the first tick starts the note
	}
}

s6PttTone_t s6PttDenyTick(s6PttDeny_t *d, uint32_t now, bool pttDown, bool silent)
{
	if (d->sounding == false)
	{
		return S6_PTT_TONE_NONE;
	}

	if ((pttDown == false) && ((now - d->startedAt) >= S6_PTT_DENY_MIN_MS))
	{
		bool started = (d->noteAt != 0xFFFFFFFFU);

		d->sounding = false;
		return (started ? S6_PTT_TONE_STOP : S6_PTT_TONE_NONE); // never started (a voice prompt or a melody first)
	}

	if ((d->noteAt == 0xFFFFFFFFU) || ((now - d->noteAt) >= S6_PTT_DENY_NOTE_MS) ||
			(silent && ((now - d->noteAt) >= S6_PTT_DENY_AGAIN_MS)))
	{
		d->noteAt = now;
		return S6_PTT_TONE_START;
	}

	return S6_PTT_TONE_NONE;
}

bool s6PttDenyIsSounding(const s6PttDeny_t *d)
{
	return (d->sounding && (d->noteAt != 0xFFFFFFFFU));
}

s6PttBusy_t s6PttBusyWait(bool pttDown, bool channelBusy)
{
	if (pttDown == false)
	{
		return S6_PTT_BUSY_GIVE_UP;
	}

	return (channelBusy ? S6_PTT_BUSY_HOLD : S6_PTT_BUSY_KEY_UP);
}

s6PttWake_t s6PttWakeStep(bool pttDown, bool triesRun, bool failed)
{
	if (failed)
	{
		return S6_PTT_WAKE_NO_REPEATER;
	}

	return ((triesRun && (pttDown == false)) ? S6_PTT_WAKE_TRY : S6_PTT_WAKE_GO_ON);
}
