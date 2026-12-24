/*
 * Sentinel6: the USB flash access map.
 * One pure function for the CPS's flash read and write commands (usb_com.c),
 * host-tested for every 4 KB sector of the 16 MB.
 *
 *   First 1 MB (the codeplug and the CPS's areas)   write: as before   read: as before
 *   0x800000, 0x801000 (the old SPDR clock record)  write: OK sent, never written (1.3.55)   read: allowed
 *   0x802000 (the Wipe mark)                        write: refused     read: allowed
 *   0x803000, 0x804000 (the magnetic model)         write: only a sector that passes s6WmmSectorCheck   read: allowed
 *   0x810000-0x81FFFF (Last Heard, 1.3.62)          write: refused     read: refused (other people's IDs, positions)
 *   Everything else above 1 MB, to 16 MB            write: refused     read: allowed (the CPS's full backup)
 *   Beyond 16 MB                                    write: refused     read: refused
 * The key table rows (raw key writes refused, reads behind the PIN) join this map with the 1.5.0 key fix (item C).
 */
#ifndef _S6_FLASH_MAP_H_
#define _S6_FLASH_MAP_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_FLASH_SIZE          0x1000000U // 16 MB
#define S6_FLASH_SECTOR        4096U
#define S6_FLASH_CPS_AREA_END  0x100000U  // the first 1 MB
#define S6_FLASH_LH_ADDR       0x810000U  // Last Heard (s6_lastheard.h S6_LH_FLASH_ADDR), never read over USB
#define S6_FLASH_LH_SIZE       0x10000U

typedef enum
{
	S6_FLASH_WRITE_REFUSE = 0, // the CPS gets a refusal; nothing is written
	S6_FLASH_WRITE_ALLOW,      // written as sent
	S6_FLASH_WRITE_ACK_ONLY,   // the CPS gets its OK; nothing is written (the old SPDR clock record)
	S6_FLASH_WRITE_MODEL       // written only if the sector passes the magnetic model check
} s6FlashWrite_t;

// The write rule for one 4 KB sector (sector number = address / 4096).
s6FlashWrite_t s6FlashMapWrite(uint32_t sector);

// True when every byte of [address, address + length) may be read over USB (length 0: false).
bool s6FlashMapRead(uint32_t address, uint32_t length);

#endif
