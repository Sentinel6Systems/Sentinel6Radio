/*
 * Sentinel6 1.3.56: the radio's magnetic model in RAM. See include/functions/s6_wmm_store.h.
 * RAM: two models (the one in use and one to check), about 2.9 KB.
 */
#include <string.h>
#include "functions/s6_wmm_store.h"
#include "hardware/SPI_Flash.h"

static s6WmmModel_t inUse;
static s6WmmModel_t checking;

void s6WmmStoreLoad(void)
{
	static const uint32_t addr[2] = { S6_WMM_ADDR_A, S6_WMM_ADDR_B };

	inUse.valid = false;
	for (int i = 0; i < 2; i++)
	{
		// The sector buffer is free here: at start-up, and after a USB sector write has finished with it
		memset(SPI_Flash_sectorbuffer, 0xFF, S6_WMM_SECTOR_BYTES);
		if (SPI_Flash_read(addr[i], SPI_Flash_sectorbuffer, S6_WMM_USED_BYTES) &&
				(s6WmmSectorCheck(SPI_Flash_sectorbuffer, &checking) == S6_WMM_OK) &&
				(s6WmmPick(&inUse, &checking) == &checking))
		{
			inUse = checking;
		}
	}
	checking.valid = false;
}

bool s6WmmStoreCheckSector(const uint8_t sector[S6_WMM_SECTOR_BYTES])
{
	bool ok = (s6WmmSectorCheck(sector, &checking) == S6_WMM_OK);
	checking.valid = false;
	return ok;
}

const s6WmmModel_t *s6WmmStoreModel(void)
{
	return (inUse.valid ? &inUse : NULL);
}
