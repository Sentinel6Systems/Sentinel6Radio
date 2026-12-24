/*
 * S6 1.3.43: PTT from USB, with the firmware's own limits (see functions/s6_usb_ptt.h).
 */
#include "functions/s6_usb_ptt.h"

void s6UsbPttInit(s6UsbPtt_t *s)
{
	s->holding = false;
	s->dropped = false;
	s->firstOnAt = 0;
	s->lastOnAt = 0;
}

uint8_t s6UsbPttCommand(s6UsbPtt_t *s, uint32_t nowMs, bool on, bool allowed)
{
	if (on == false)
	{
		s->holding = false;
		s->dropped = false;
		return S6_USB_PTT_DONE;
	}

#if !defined(S6_USB_PTT_NEG_ALLOWED)
	if (allowed == false)
	{
		s->holding = false;
		return S6_USB_PTT_NOT_ALLOWED;
	}
#else
	(void)allowed;
#endif

	if (s->dropped)
	{
		return S6_USB_PTT_DROPPED;
	}

	if (s->holding == false)
	{
		s->holding = true;
		s->firstOnAt = nowMs;
	}
	s->lastOnAt = nowMs;

	return S6_USB_PTT_DONE;
}

bool s6UsbPttHeld(s6UsbPtt_t *s, uint32_t nowMs, bool allowed, bool hostActive)
{
	if (s->holding == false)
	{
		return false;
	}

#if !defined(S6_USB_PTT_NEG_ALLOWED)
	if (allowed == false)
	{
		s->holding = false;
		return false;
	}
#else
	(void)allowed;
#endif

	bool limit = (hostActive == false);
#if !defined(S6_USB_PTT_NEG_KEEPALIVE)
	limit = limit || ((uint32_t)(nowMs - s->lastOnAt) >= S6_USB_PTT_KEEPALIVE_MS);
#endif
#if !defined(S6_USB_PTT_NEG_MAX)
	limit = limit || ((uint32_t)(nowMs - s->firstOnAt) >= S6_USB_PTT_MAX_MS);
#endif
	if (limit)
	{
		s->holding = false;
		s->dropped = true;
		return false;
	}

	return true;
}

#if (defined(S6_USB_PTT_NEG_ALLOWED) || defined(S6_USB_PTT_NEG_KEEPALIVE) || defined(S6_USB_PTT_NEG_MAX)) && defined(__arm__)
#error "S6_USB_PTT_NEG_* are host-test negative controls only"
#endif
