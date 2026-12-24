/*
 * Sentinel6: the USB flash access map. See include/functions/s6_flash_map.h.
 */
#include "functions/s6_flash_map.h"
#include "functions/s6_spdr_clock.h"
#include "functions/s6_wipe.h"
#include "functions/s6_wmm.h"

#if (defined(S6_FLASH_NEG_OPEN_ABOVE_1MB) || defined(S6_FLASH_NEG_WIPE_WRITABLE) || defined(S6_FLASH_NEG_NO_END_CHECK) || defined(S6_FLASH_NEG_LH_READABLE)) && defined(__arm__)
#error the S6_FLASH_NEG_ negative controls are for the host test only
#endif

_Static_assert(S6_WIPE_AREA_END == S6_FLASH_CPS_AREA_END, "the CPS area and the wiped area must be the same 1 MB");

s6FlashWrite_t s6FlashMapWrite(uint32_t sector)
{
	if (sector >= (S6_FLASH_SIZE / S6_FLASH_SECTOR))
	{
		return S6_FLASH_WRITE_REFUSE;
	}
	if (sector < (S6_FLASH_CPS_AREA_END / S6_FLASH_SECTOR))
	{
		return S6_FLASH_WRITE_ALLOW;
	}
	if (s6SpdrRecordSector(sector))
	{
		return S6_FLASH_WRITE_ACK_ONLY;
	}
	if ((sector == (S6_WMM_ADDR_A / S6_FLASH_SECTOR)) || (sector == (S6_WMM_ADDR_B / S6_FLASH_SECTOR)))
	{
		return S6_FLASH_WRITE_MODEL;
	}
#if defined(S6_FLASH_NEG_WIPE_WRITABLE)
	if (sector == (S6_WIPE_MARK_ADDR / S6_FLASH_SECTOR))
	{
		return S6_FLASH_WRITE_ALLOW;
	}
#endif
#if defined(S6_FLASH_NEG_OPEN_ABOVE_1MB)
	if (sector == 0x900U)
	{
		return S6_FLASH_WRITE_ALLOW;
	}
#endif
	return S6_FLASH_WRITE_REFUSE;
}

bool s6FlashMapRead(uint32_t address, uint32_t length)
{
#if defined(S6_FLASH_NEG_NO_END_CHECK)
	return (length != 0U) && (address < S6_FLASH_SIZE);
#else
	if ((length == 0U) || (address >= S6_FLASH_SIZE) || (length > (S6_FLASH_SIZE - address)))
	{
		return false;
	}
#if !defined(S6_FLASH_NEG_LH_READABLE)
	// S6 1.3.62: Last Heard (other people's IDs and positions) is never read over USB: refused if any byte is in it
	if ((address < (S6_FLASH_LH_ADDR + S6_FLASH_LH_SIZE)) && ((address + length) > S6_FLASH_LH_ADDR))
	{
		return false;
	}
#endif
	return true;
#endif
}
