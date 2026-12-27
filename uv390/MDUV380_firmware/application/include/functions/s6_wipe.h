/*
 * Sentinel6 1.3.5: "Wipe Radio".
 *
 * The four steps: 1) wipe keys, 2) wipe codeplug, 3) lock the radio with a black screen
 * that says "NO CODEPLUG", 4) fill the codeplug and key area with noise.
 *
 * Wiped: the first 1 MB of the SPI flash (sectors 0x000000..0x0FF000) except the calibration
 * working copy at 0x010000. Kept: 0x010000, the factory calibration (security registers), the
 * SPDR record sectors 0x800000 / 0x801000, everything above 1 MB, the firmware.
 *
 * How it runs: the menu only writes a mark into sector 0x802000 and restarts the radio. The
 * wipe itself runs at power-on, before any setting, codeplug or key is read, so a battery pull
 * at any point just starts it again. When it is done the radio stays locked: USB for the CPS
 * only. While locked, a sector of the wiped area that the CPS has not written in this session
 * reads as blank (0xFF), so the noise is never taken for data. When a CPS session that wrote a
 * codeplug ends, the firmware erases every wiped sector the session did not write, clears the
 * mark and restarts as a normal radio.
 */
#ifndef _S6_WIPE_H_
#define _S6_WIPE_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_WIPE_MARK_ADDR      0x802000U // one 4 KB sector, used by nothing else
#define S6_WIPE_AREA_END       0x100000U // first address that is NOT wiped
#define S6_WIPE_KEEP_SECTOR    0x010000U // calibration working copy: never touched
#define S6_WIPE_SECTORS        (S6_WIPE_AREA_END / 4096U) // 256

void s6WipeRequest(void);                 // menu: write the mark and restart. Returns only when it cannot start ("Wipe Failed")
void s6WipeBootCheck(void);               // power-on, right after SPI_Flash_init(). Does not return when wiping or locked
bool s6WipeIsLocked(void);                // true while the NO CODEPLUG lock is active
bool s6WipeReadIsBlank(uint32_t addr);    // this address reads as 0xFF while locked
bool s6WipeLockedRead(uint32_t addr, uint8_t *dataBuf, int size, void (*rawRead)(uint32_t, uint8_t *, int)); // SPI_Flash_read() while locked
void s6WipeNoteSectorWrite(uint32_t addr);// SPI_Flash_eraseSector(): the sector is being rewritten
bool s6WipeLockedCommand(uint8_t command, const uint8_t *request); // usb_com: true = handled here (just acknowledge)

// Called for every CPS request (S6 1.3.8): a locked radio ends the session only after the CPS
// has been silent for 2 s following its end command.
void s6WipeNoteActivity(void);

// Restart into the TYT bootloader (firmware update mode) without the PTT + top button combo.
// Changes nothing that lasts: a power cycle returns to the firmware. Does not return.
void s6JumpToBootloader(void);

#endif
