/*
 * Sentinel6 1.3.10: the DMR contact list with a capped RAM cache. See s6_contacts.h.
 */
#include <string.h>
#include "functions/s6_contacts.h"

static s6ContactEntry_t cache[S6_CONTACTS_CACHE_MAX];
static int cachedCount = 0;
static int totalCount = 0;
static int typeCount[3] = { 0, 0, 0 };   // CONTACT_CALLTYPE_TG 0, _PC 1, _ALL 2
static s6ContactReadFn_t readSlot = NULL;

void s6ContactsInit(s6ContactReadFn_t read)
{
	readSlot = read;
	cachedCount = 0;
	totalCount = 0;
	memset(typeCount, 0, sizeof(typeCount));

	for (int slot = 0; slot < S6_CONTACTS_SLOTS; slot++)
	{
		uint32_t tgOrPCNum;

		if ((readSlot != NULL) && readSlot(slot, &tgOrPCNum))
		{
			uint8_t callType = (uint8_t)(tgOrPCNum >> 24);

			if (cachedCount < S6_CONTACTS_CACHE_MAX)
			{
				cache[cachedCount].tgOrPCNum = tgOrPCNum;
				cache[cachedCount].index = (uint16_t)(slot + 1);
				cachedCount++;
			}

			if (callType < 3)
			{
				typeCount[callType]++;
			}
			totalCount++;
		}
	}
}

int s6ContactsCount(uint8_t callType)
{
	return ((callType < 3) ? typeCount[callType] : 0);
}

int s6ContactsTotal(void)
{
	return totalCount;
}

int s6ContactsCached(void)
{
	return cachedCount;
}

void s6ContactsIterStart(s6ContactIter_t *it, int pos)
{
	s6ContactEntry_t skipped;

	it->pos = 0;
	it->nextSlot = ((cachedCount > 0) ? cache[cachedCount - 1].index : 0);

	if (pos <= 0)
	{
		return;
	}

	if (pos <= cachedCount)
	{
		it->pos = pos;
		return;
	}

	it->pos = cachedCount;
	while ((it->pos < pos) && s6ContactsIterNext(it, &skipped))
	{
	}
}

bool s6ContactsIterNext(s6ContactIter_t *it, s6ContactEntry_t *entry)
{
	if (it->pos < cachedCount)
	{
		*entry = cache[it->pos];
		it->pos++;
		return true;
	}

	if ((it->pos >= totalCount) || (readSlot == NULL))
	{
		return false;
	}

	// Past the cache: read on from the slot after the last one returned
	while (it->nextSlot < S6_CONTACTS_SLOTS)
	{
		uint32_t tgOrPCNum;
		int slot = it->nextSlot++;

		if (readSlot(slot, &tgOrPCNum))
		{
			entry->tgOrPCNum = tgOrPCNum;
			entry->index = (uint16_t)(slot + 1);
			it->pos++;
			return true;
		}
	}

	return false;
}
