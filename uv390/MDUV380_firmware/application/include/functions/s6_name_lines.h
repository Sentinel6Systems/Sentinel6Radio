/*
 * S6 1.3.41: a channel name on the home screen card is
 * never cut. Left of the card's column there is room for 13 characters of the medium font (110 px, 8 px each):
 *   1-13 characters: one line (big, reduced or medium, as before: uiHomeScreen.c drawBigNameLeft);
 *   14-16 characters: two medium lines, split at the last space that keeps both lines within 13 characters; with no
 *   such space, split at 13 characters.
 * Host-tested.
 */
#ifndef _S6_NAME_LINES_H_
#define _S6_NAME_LINES_H_

#include <stddef.h>
#include <string.h>

#if defined(S6_NAME_LINES_NEG) && !defined(S6_HOST_TEST)
#error "S6_NAME_LINES_NEG is a host-test negative control only"
#endif

#define S6_NAME_LINE_CHARS 13U // medium characters left of the column (LEFT_ROOM 110 / 8)

// name: trailing spaces already dropped, at most 16 characters. line1, line2: at least S6_NAME_LINE_CHARS + 1 bytes
// each (line2 can be longer only when the name is: it gets what is left). Returns the number of lines, 1 or 2.
static inline int s6NameLines(const char *name, char *line1, char *line2, size_t lineSize)
{
	size_t len = strlen(name);
	size_t cut = S6_NAME_LINE_CHARS;
	size_t next = S6_NAME_LINE_CHARS;

	line2[0] = 0;
	if ((len <= S6_NAME_LINE_CHARS) || (lineSize < 2U))
	{
		size_t n = ((len < (lineSize - 1U)) ? len : (lineSize - 1U));

		memcpy(line1, name, n);
		line1[n] = 0;
		return 1;
	}

#if defined(S6_NAME_LINES_NEG)
	// 1.3.40: one line, cut to 13 characters
	memcpy(line1, name, S6_NAME_LINE_CHARS);
	line1[S6_NAME_LINE_CHARS] = 0;
	return 1;
#endif

	// the last space whose two sides both fit in a line
	for (size_t i = S6_NAME_LINE_CHARS; i > 0U; i--)
	{
		if ((name[i] == ' ') && ((len - i - 1U) <= S6_NAME_LINE_CHARS))
		{
			cut = i;
			next = i + 1U;
			break;
		}
	}

	// the first line without the spaces before the split
	while ((cut > 0U) && (name[cut - 1U] == ' '))
	{
		cut--;
	}
	if (cut > (lineSize - 1U))
	{
		cut = (lineSize - 1U);
	}
	memcpy(line1, name, cut);
	line1[cut] = 0;

	{
		size_t n = (len - next);

		if (n > (lineSize - 1U))
		{
			n = (lineSize - 1U);
		}
		memcpy(line2, (name + next), n);
		line2[n] = 0;
	}
	return 2;
}

#endif
