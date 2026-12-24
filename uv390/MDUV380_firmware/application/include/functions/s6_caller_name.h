/*
 * S6 1.3.41: the caller's name on the CALL card.
 *
 * A contact name from the radio's contacts (the codeplug, 16 characters at most) is shown WHOLE, spaces and all:
 * "Radio B" stays "Radio B" (1.3.39/1.3.40 showed "Radio" big, cut at the first space). A DMR ID database entry or a
 * talker alias ("callsign name") keeps the old split: the callsign is the name, the rest goes to the second text.
 *
 * 1.3.67: the name is always in the medium font (8 px a character), centred on the whole
 * 160 px: 16 x 8 = 128, so a 16-character contact name is never cut (test_caller_name). The 1.3.41 rule of three
 * sizes (big, reduced, medium) is gone.
 */
#ifndef _S6_CALLER_NAME_H_
#define _S6_CALLER_NAME_H_

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#if defined(S6_CALLER_NAME_NEG) && !defined(S6_HOST_TEST)
#error "S6_CALLER_NAME_NEG is a host-test negative control only"
#endif

// big: the name drawn on the card (bigSize bytes with the 0); rest: the second text ("" when the name is whole).
// wholeName: the source is a contact's name from the radio's contacts.
static inline void s6CallerSplit(const char *source, bool wholeName, char *big, size_t bigSize, char *rest, size_t restSize)
{
	const char *space = strchr(source, ' ');
	size_t len;

#if defined(S6_CALLER_NAME_NEG)
	wholeName = false; // 1.3.40: every name cut at its first space
#endif
	if (wholeName)
	{
		space = NULL;
	}

	len = ((space != NULL) ? (size_t)(space - source) : strlen(source));
	if (len > (bigSize - 1U))
	{
		len = (bigSize - 1U);
	}
	memcpy(big, source, len);
	big[len] = 0;

	if (restSize > 0U)
	{
		rest[0] = 0;
		if (space != NULL)
		{
			size_t restLen = strlen(space + 1);

			if (restLen > (restSize - 1U))
			{
				restLen = (restSize - 1U);
			}
			memcpy(rest, (space + 1), restLen);
			rest[restLen] = 0;
		}
	}
}

#endif
