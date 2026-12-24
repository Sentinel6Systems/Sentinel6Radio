/*
 * Sentinel6 1.3.10: which build (5 W or 10 W) made the calibration working copy at 0x010000.
 *
 * The working copy is the factory calibration (flash chip security registers) with the power
 * values converted for one board type. A copy made by the other build is wrong for this one, so
 * it is rebuilt from the factory values: flashing the right firmware then repairs a wrong pick.
 * The build is recorded in the table's last 8 bytes (UnknownBlock26, which nothing reads), in
 * the same 256-byte flash page as the marker, so the two are always written together.
 */
#ifndef _S6_CAL_H_
#define _S6_CAL_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_CAL_STAMP_LEN  8

typedef enum
{
	S6_CAL_USE = 0, // the copy was made by this build: use it as it is
	S6_CAL_STAMP,   // valid copy from a build before 1.3.10 (no record): keep it, record this build
	S6_CAL_REBUILD  // no valid copy, or made by the other build: rebuild from the factory values
} s6CalAction_t;

s6CalAction_t s6CalDecide(bool markerOk, const uint8_t *stamp, bool is10W);
void s6CalStampSet(uint8_t *stamp, bool is10W);

#endif
