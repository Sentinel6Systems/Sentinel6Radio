/*
 * Sentinel6 1.3.10: the DMR contact list with a capped RAM cache.
 *
 * The codeplug holds up to 1,024 contacts. RAM keeps the first S6_CONTACTS_CACHE_MAX of them
 * (number, call type and slot, 6 bytes each); contacts past that are read from the codeplug
 * flash when a lookup gets there. Counts always cover every contact. A codeplug with no more
 * than S6_CONTACTS_CACHE_MAX contacts behaves exactly as before.
 *
 * The list is the non-empty contacts in slot order. A position is the place in that list
 * (0 = first contact), as the old cache array index was.
 */
#ifndef _S6_CONTACTS_H_
#define _S6_CONTACTS_H_

#include <stdint.h>
#include <stdbool.h>

#define S6_CONTACTS_SLOTS      1024   // CODEPLUG_CONTACTS_MAX
#define S6_CONTACTS_CACHE_MAX   512

typedef struct __attribute__((packed))
{
	uint32_t tgOrPCNum;   // number (24 bits) | call type << 24
	uint16_t index;       // slot + 1 (1..1024)
} s6ContactEntry_t;

// Reads slot 0..1023. Returns false for an empty or unreadable slot; else sets *tgOrPCNum to
// the number with the call type in the top byte.
typedef bool (*s6ContactReadFn_t)(int slot, uint32_t *tgOrPCNum);

typedef struct
{
	int pos;        // position of the next entry
	int nextSlot;   // first slot to read when the cache has run out
} s6ContactIter_t;

void s6ContactsInit(s6ContactReadFn_t read);   // (re)reads every slot
int s6ContactsCount(uint8_t callType);         // every contact of that call type
int s6ContactsTotal(void);
int s6ContactsCached(void);                    // how many sit in RAM
void s6ContactsIterStart(s6ContactIter_t *it, int pos);
bool s6ContactsIterNext(s6ContactIter_t *it, s6ContactEntry_t *entry);  // entry is at it->pos - 1 afterwards

#endif
