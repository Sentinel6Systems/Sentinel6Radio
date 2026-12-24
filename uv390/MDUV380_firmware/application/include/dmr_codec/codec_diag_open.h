/*
 * Sentinel6: measurements of the open codec on the radio (build option OPEN_CODEC_DIAG=1,
 * with OPEN_CODEC=1). For trial images only. Read over USB
 * (reads only).
 */
#ifndef _S6_CODEC_DIAG_OPEN_H_
#define _S6_CODEC_DIAG_OPEN_H_

#if defined(OPEN_CODEC_DIAG)

#include <stdint.h>

#define OPEN_CODEC_DIAG_MAGIC   0x44433653U // "S6CD" as the bytes are stored
#define OPEN_CODEC_DIAG_VERSION 1U
#define OPEN_CODEC_DIAG_LATE    8
#define OPEN_CODEC_DIAG_FIRST   6

// All fields are 32 bits, little endian. Times are microseconds of elapsed time: interrupts
// and other tasks that ran in between are included, as they are for the transmit deadline.
typedef struct
{
	uint32_t magic;
	uint32_t version;
	uint32_t cyclesPerMs;                         // processor clock, cycles a millisecond
	// since power-on
	uint32_t encFrames;                           // frames encoded
	uint32_t encSumUs;                            // codecEncodeBlock(): total time
	uint32_t encMaxUs;                            //   slowest frame
	uint32_t encCoreSumUs;                        // the encoder alone (no AES, no error correction): total
	uint32_t encCoreMaxUs;                        //   slowest frame
	uint32_t decFrames;                           // frames decoded
	uint32_t decSumUs;                            // codecDecode(): total time
	uint32_t decMaxUs;                            //   slowest frame
	uint32_t txCalls;                             // transmissions started
	// the last transmission
	uint32_t txEncrypted;                         // 1 = encrypted call
	uint32_t txBursts;                            // voice bursts handed to the HR-C6000
	uint32_t txLateBursts;                        // of those: silence sent, because 3 frames were not ready
	uint32_t txLateIndex[OPEN_CODEC_DIAG_LATE];   // which bursts those were (0 = the first voice burst); the first 8
	uint32_t txFrames;                            // frames encoded
	uint32_t txEncMaxUs;                          // slowest frame of this transmission
	uint32_t txEncMaxFrame;                       //   and its number (0 = the first)
	uint32_t txEncFirstUs[OPEN_CODEC_DIAG_FIRST]; // time of each of the first 6 frames
	uint32_t stackFreeMinBytes;                   // least free stack seen in the task that encodes
} openCodecDiag_t;

extern volatile openCodecDiag_t openCodecDiag;

uint32_t openCodecDiagNow(void);                                  // cycle counter
void openCodecDiagTxStart(int encrypted);                         // a transmission starts (timeslot interrupt)
void openCodecDiagBurst(int ready);                               // a voice burst goes to the chip (timeslot interrupt)
void openCodecDiagEncode(uint32_t start, uint32_t coreStart, uint32_t coreEnd, uint32_t end);
void openCodecDiagDecode(uint32_t start, uint32_t end);
void openCodecDiagStack(void);

#endif /* OPEN_CODEC_DIAG */

#endif /* _S6_CODEC_DIAG_OPEN_H_ */
