/*
 * Sentinel6 1.3.11: the DMR receive filter by destination. See functions/s6_rxfilter.h.
 * This is the old HRC6000CheckTalkGroupFilter() with the filter fixed at "RX Group List", and
 * "None" only while Monitor is on.
 */
#include "functions/s6_rxfilter.h"

bool s6RxRouteAccept(bool spdrChannel, bool callIsSpdr)
{
	if (spdrChannel)
	{
		return false; // R3; stage 4: an SPDR call that passes the key check (R40) goes to the SPDR receiver
	}

	return (callIsSpdr == false); // R2
}

bool s6RxFilterAccept(const s6RxFilterIn_t *in)
{
	uint32_t rx = in->receivedTgOrPcId;

	if (s6RxRouteAccept(in->spdrChannel, in->callIsSpdr) == false)
	{
		return false;
	}

	if ((rx >> 24) == S6_RXF_PC_CALL_FLAG)
	{
		if (in->privateCallsAllowed || ((in->selectedTgOrPcId >> 24) == S6_RXF_PC_CALL_FLAG))
		{
			// Private calls to this radio; while monitoring, every private call
			if (in->monitor || (rx == (in->ownDmrId | (S6_RXF_PC_CALL_FLAG << 24))))
			{
				return true;
			}
		}
		else
		{
			return false;
		}
	}

	// All Call bypasses filtering
	if (rx == S6_RXF_ALL_CALL_VALUE)
	{
		return true;
	}

	if (in->monitor)
	{
		return true;
	}

	for (int i = 0; i < in->numTGs; i++)
	{
		if (in->rxGroupTGs[i] == rx)
		{
			return true;
		}
	}

	// Also the selected talkgroup, even when it is not in the list (or there is no list)
	return ((in->selectedTgOrPcId & 0x00FFFFFFU) == rx);
}
