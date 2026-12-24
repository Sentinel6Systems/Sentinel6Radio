/*
 * Sentinel6 SPDR: a fixed test sound for Codec 2, integer arithmetic only (see spdr_test_sound.c).
 * Used by the host test and by the Codec 2 timing test image.
 */
#ifndef SPDR_TEST_SOUND_H
#define SPDR_TEST_SOUND_H

#include <stdint.h>
#include <stdbool.h>

#define SPDR_TEST_SOUND_SAMPLES 24000U // 3 s at 8 kHz

typedef struct
{
	int32_t a1, a2, g; // Q14: y = g*x + a1*y1 - a2*y2
	int32_t y1, y2;
} spdrTestRes_t;

typedef struct
{
	uint32_t n;      // sample number in the sound
	uint32_t phase;  // place in the pitch period
	uint32_t noise;  // noise generator state
	spdrTestRes_t res[4];
} spdrTestSound_t;

void spdrTestSoundInit(spdrTestSound_t *s);
int16_t spdrTestSoundNext(spdrTestSound_t *s);

#endif
