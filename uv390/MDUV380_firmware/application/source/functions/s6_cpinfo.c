/*
 * S6 1.3.48 / 1.3.51: the lines under the picture on the boot / About screen (functions/s6_cpinfo.h).
 * No radio calls here, so the host tests build it as it is.
 */
#include <stdio.h>
#include <string.h>
#include "functions/s6_cpinfo.h"

static char shown(uint8_t c)
{
	return (((c >= 0x20) && (c <= 0x7E)) ? (char)c : '?');
}

// Adds text to line, never past S6_CPINFO_LINE_MAX characters
static void lineAdd(char *line, const char *text)
{
	size_t n = strlen(line);

	while ((*text != 0) && (n < S6_CPINFO_LINE_MAX))
	{
		line[n++] = *text++;
	}
	line[n] = 0;
}

void s6CpInfoLine(const uint8_t *block, bool present, char *line)
{
	char name[S6_CPINFO_LINE_MAX + 1];
	char rev[16];
	int n = 0;
	int room;

	if ((present == false) || (block == NULL))
	{
		snprintf(line, (S6_CPINFO_LINE_MAX + 1), "%s", "No codeplug name");
		return;
	}

	uint32_t r = ((uint32_t)block[40]) | ((uint32_t)block[41] << 8) | ((uint32_t)block[42] << 16) | ((uint32_t)block[43] << 24);
	snprintf(rev, sizeof(rev), "  R%lu", (unsigned long)r);
	room = S6_CPINFO_LINE_MAX - (int)strlen(rev);

	while ((n < S6_CPINFO_NAME_LEN) && (n < room) && (block[n] != 0))
	{
		name[n] = shown(block[n]);
		n++;
	}
	name[n] = 0;

	line[0] = 0;
	lineAdd(line, ((n == 0) ? "No codeplug name" : name));
	lineAdd(line, rev);
}

void s6RadioIdLine(const char *radioName, uint32_t dmrId, char *line)
{
	char name[S6_RADIO_NAME_LEN + 1];
	char id[12];
	int n = 0;
	bool hasId = ((dmrId != 0) && (dmrId <= S6_DMR_ID_MAX));

	while ((radioName != NULL) && (radioName[n] != 0) && (n < S6_RADIO_NAME_LEN))
	{
		name[n] = shown((uint8_t)radioName[n]);
		n++;
	}
	while ((n > 0) && (name[n - 1] == ' '))
	{
		n--;
	}
	name[n] = 0;

	snprintf(id, sizeof(id), "%lu", (unsigned long)dmrId);
	line[0] = 0;
	lineAdd(line, name);
	if ((n > 0) && hasId)
	{
		lineAdd(line, "  ");
	}
	if (hasId)
	{
		lineAdd(line, id);
	}
}
