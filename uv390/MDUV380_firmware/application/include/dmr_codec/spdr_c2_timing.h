/*
 * Sentinel6 SPDR step 3: the Codec 2 timing test (TEST-ONLY image, build switch SPDR_C2_TIMING).
 * Started and read over USB (CPS 0xB2 / 0xB3). It transmits nothing and writes
 * nothing to flash: it only runs Codec 2 on a built-in test sound and times it.
 */
#ifndef SPDR_C2_TIMING_H
#define SPDR_C2_TIMING_H

#if defined(SPDR_C2_TIMING)

#include <stdint.h>

// Start a run if none is running. Returns the state after the call (see spdr_c2_timing.c).
uint32_t spdrC2TimingStart(void);
// part 0: copy the result block (little endian uint32 fields) into out; part 1..7: the profile, 1024 bytes
// each (v4). Returns the number of bytes.
int spdrC2TimingRead(uint32_t part, uint8_t *out, int max);

/* v6: the load measurement (CPS 0xB4 start / 0xB5 read). For `seconds` (1-25) it counts
 * every task's processor time from the task switches, the main loop's wait for its next 1 ms round apart from
 * its work, the HR-C6000 interrupts and the AMBE coder, and the busiest 20 ms and 40 ms. Meant to run during a
 * call. It changes nothing in the radio's behaviour. */
#include <stdbool.h>
uint32_t spdrLoadStart(uint32_t seconds);
int spdrLoadRead(uint8_t *out, int max);
void spdrLoadMainSpin(bool spinning);              // applicationMain.c, around its 1 ms wait
void spdrLoadHrcIsr(uint32_t cycles);              // stm32f4xx_it.c, the HR-C6000 interrupts
void spdrLoadAmbeBegin(void);                      // HR-C6000.c, before codecDecode / codecEncodeBlock (v7)
void spdrLoadAmbe(bool encode, uint32_t cycles);   // HR-C6000.c, after codecDecode / codecEncodeBlock

#endif
#endif
