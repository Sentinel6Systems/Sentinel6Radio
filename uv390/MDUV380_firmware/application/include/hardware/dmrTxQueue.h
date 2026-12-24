/*
 * S6 1.3.4: the line of encoded voice frames waiting for their burst (HR-C6000.c, deferredUpdateBuffer).
 *
 * Each voice burst which goes out as silence because the encoder was late leaves 3 more frames
 * waiting than before: the air skipped a burst, the encoder still encodes all the microphone audio.
 * Nothing stopped the encoder from writing past the end of the line (upstream OpenGD77 too): after
 * a few late bursts in one call the frames went out in the wrong order until the call ended, and
 * on an encrypted call at the wrong keystream place.
 *
 * Rule: when the line is full, the encoder does not encode; the oldest 20 ms of microphone audio
 * are dropped instead. Audio dropped BEFORE it is encoded (and encrypted) moves no later frame.
 *
 * Pure code, shared by the radio and the host test.
 */
#ifndef _S6_DMR_TX_QUEUE_H_
#define _S6_DMR_TX_QUEUE_H_

/* framesWaiting: encoded frames not yet sent. capacityFrames: frames the line can hold.
 * Returns 1 when one more frame must not be encoded now. */
static inline int dmrTxQueueIsFull(int framesWaiting, int capacityFrames)
{
	return ((framesWaiting >= capacityFrames) ? 1 : 0);
}

#endif
