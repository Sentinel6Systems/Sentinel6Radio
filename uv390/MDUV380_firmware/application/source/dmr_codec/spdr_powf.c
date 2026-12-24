/*
 * Sentinel6 SPDR: a faster powf for Codec 2's decoder post filter (P1). Linked with -Wl,--wrap=powf, so
 * every powf call in the image comes here first; Codec 2's files are not changed.
 *
 * Codec 2 1.2.0 calls powf in three ways (quantise.c):
 *   lpc_post_filter   powf(Rw[i], beta), beta = LPCPF_BETA = 0.2, Rw > 0      decoder only, 256 calls per 10 ms
 *   speech_to_uq_lsps powf(0.994, (float)i), i = 0..order                     encoder
 *   quantise_WoE / decode_WoE  powf(2.0, xq[0])                               encoder / decoder
 * The fast path is taken only for y == 0.2f and a normal x > 0 that is not 2.0f. So the encoder's calls
 * never take it (their y is a whole number, or their x is 2.0f), and the encoder's bits cannot change;
 * only the decoded sound changes, by about one float rounding step. Every other call, in Codec 2 or
 * elsewhere in the firmware, goes to the library's powf unchanged.
 *
 * x^0.2 is the fifth root of x: a first guess from the float's bits (exponent divided by 5), then three
 * Newton steps y = 0.8 y + 0.2 x / y^4, which bring the relative error from a few per cent to float precision.
 */
#if defined(ENABLE_SPDR) || defined(SPDR_HOST_TEST) // SPDR (since stage 3) and the timing image

#include <stdint.h>
#include <string.h>

float __real_powf(float x, float y);
float __wrap_powf(float x, float y);

float __wrap_powf(float x, float y)
{
	uint32_t bits;
	memcpy(&bits, &x, sizeof(bits));
	// normal, positive, finite x (exponent field 1..254, sign 0), not 2.0f, and y exactly 0.2f
	if ((y != 0.2f) || (x == 2.0f) || ((bits >> 23) == 0U) || ((bits >> 23) >= 255U))
	{
		return __real_powf(x, y);
	}
	int32_t e = (int32_t)bits - 0x3F800000;
	uint32_t g = (uint32_t)(0x3F800000 + (e / 5));
	float r;
	memcpy(&r, &g, sizeof(r));
	for (int k = 0; k < 3; k++)
	{
		float r2 = r * r;
		r = (0.8f * r) + ((0.2f * x) / (r2 * r2));
	}
	return r;
}

#endif
