/*
 * Sentinel6: the sectors of the old SPDR clock record (stage 2, removed in 1.3.55 with the time counter: T13).
 *
 * The record lived in two 4 KB sectors of the SPI flash, 0x800000 and 0x801000. From 1.3.55 nothing reads or writes
 * them. A CPS write of either sector is
 * acknowledged and never written (usb_com.c), as before.
 */
#ifndef _S6_SPDR_CLOCK_H_
#define _S6_SPDR_CLOCK_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_SPDR_RECORD_ADDR0   0x800000U
#define S6_SPDR_RECORD_ADDR1   0x801000U

// USB: is this 4 KB sector one of the old record's?
static inline bool s6SpdrRecordSector(uint32_t sector)
{
	return (((sector * 4096U) == S6_SPDR_RECORD_ADDR0) || ((sector * 4096U) == S6_SPDR_RECORD_ADDR1));
}

#endif
