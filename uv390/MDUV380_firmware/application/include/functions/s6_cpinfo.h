/*
 * S6 1.3.48 / 1.3.51: the lines under the picture on the boot / About screen.
 *
 * The S6 CPS writes the Codeplug Name and revision as custom data block type 12 (CODEPLUG_CUSTOM_DATA_TYPE_CODEPLUG_INFO),
 * 48 bytes:
 *   bytes 0-39  the Codeplug Name, ASCII, padded with 0x00 (the CPS keeps it to 21 characters from 1.3.51)
 *   bytes 40-43 the revision, uint32 little-endian (1-99 from 1.3.51)
 *   bytes 44-47 the save date, uint32 YYYYMMDD little-endian (the CPS shows it on Read; the radio skips it)
 * The firmware only reads the block.
 *
 * 1.3.51: the first line is the radio's own Radio Name (codeplug
 * 0x00E0, 8 characters) and DMR ID (codeplug 0x00E8, the ID it transmits), two spaces between; the second
 * "<name>  R<rev>" (two spaces), or "No codeplug name" without a block.
 */
#ifndef _S6_CPINFO_H_
#define _S6_CPINFO_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_CPINFO_LEN       48
#define S6_CPINFO_NAME_LEN  40
#define S6_CPINFO_LINE_MAX  26  // characters of the small font (6 pixels) across the 160-pixel screen
#define S6_DMR_ID_MAX       16777215U  // 24 bits; a larger value (an erased or bad field) is no ID
#define S6_RADIO_NAME_LEN   8          // the codeplug's Radio Name field (0x00E0)

// Line 1 from the block: "<name>  R<rev>", the name cut so the whole line fits S6_CPINFO_LINE_MAX (21 characters
// with a 1-99 revision); a character outside 0x20-0x7E shows as '?'. No block: "No codeplug name". A block with an
// empty name: "No codeplug name  R<rev>". line holds S6_CPINFO_LINE_MAX + 1 characters.
void s6CpInfoLine(const uint8_t *block, bool present, char *line);

// Line 2: "<radio name>  <DMR ID>". The name (at most S6_RADIO_NAME_LEN characters) loses its trailing spaces; a character outside 0x20-0x7E shows as '?'. An
// empty name shows the ID alone, an ID of 0 or over S6_DMR_ID_MAX shows the name alone, both empty an empty line.
// line holds S6_CPINFO_LINE_MAX + 1 characters.
void s6RadioIdLine(const char *radioName, uint32_t dmrId, char *line);

#endif
