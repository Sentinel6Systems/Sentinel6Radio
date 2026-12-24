/*
 * Sentinel6 1.3.10: calibration working copy, 5 W or 10 W build (see functions/s6_cal.h).
 */
#include <string.h>
#include "functions/s6_cal.h"

static const uint8_t S6_CAL_STAMP_5W[S6_CAL_STAMP_LEN]  = { 'S', '6', 'C', 'A', 'L', '0', '5', 0x00 };
static const uint8_t S6_CAL_STAMP_10W[S6_CAL_STAMP_LEN] = { 'S', '6', 'C', 'A', 'L', '1', '0', 0x00 };

s6CalAction_t s6CalDecide(bool markerOk, const uint8_t *stamp, bool is10W)
{
	const uint8_t *own   = (is10W ? S6_CAL_STAMP_10W : S6_CAL_STAMP_5W);
	const uint8_t *other = (is10W ? S6_CAL_STAMP_5W : S6_CAL_STAMP_10W);

	if (markerOk == false)
	{
		return S6_CAL_REBUILD; // as before 1.3.10: no valid copy (a radio fresh from OEM firmware)
	}
	if (memcmp(stamp, own, S6_CAL_STAMP_LEN) == 0)
	{
		return S6_CAL_USE;
	}
	if (memcmp(stamp, other, S6_CAL_STAMP_LEN) == 0)
	{
		return S6_CAL_REBUILD; // the other board type's conversion: the repair after a wrong pick
	}
	// A copy made before 1.3.10 holds factory bytes here. On the test radios it was made by the
	// matching build, and the Calibration menu may have trimmed it: keep it.
	return S6_CAL_STAMP;
}

void s6CalStampSet(uint8_t *stamp, bool is10W)
{
	memcpy(stamp, (is10W ? S6_CAL_STAMP_10W : S6_CAL_STAMP_5W), S6_CAL_STAMP_LEN);
}
