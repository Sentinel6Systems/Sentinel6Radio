/*
 * Sentinel6 1.3.56: the radio's magnetic model (s6_wmm.h) kept in RAM. Both SPI flash sectors are checked at start-up
 * and after every CPS write of one of them; the valid one with the higher sequence number is used. No model: the
 * Magnetic bearing falls back to T (s6_location.h).
 */
#ifndef _S6_WMM_STORE_H_
#define _S6_WMM_STORE_H_

#include <stdbool.h>
#include <stdint.h>
#include "functions/s6_wmm.h"

void s6WmmStoreLoad(void);                                  // start-up, and after a model sector is written
bool s6WmmStoreCheckSector(const uint8_t sector[S6_WMM_SECTOR_BYTES]); // a CPS write: true when it may be written
const s6WmmModel_t *s6WmmStoreModel(void);                 // the model in use, or NULL

#endif
