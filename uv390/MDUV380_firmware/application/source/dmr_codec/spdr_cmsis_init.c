/*
 * Sentinel6 SPDR: Codec 2's ARM FFT path (FDV_ARM_MATH, codec2_fft.c) initialises its real FFTs with CMSIS-DSP's
 * generic arm_rfft_fast_init_f32(), whose size switch keeps the tables of every size from 32 to 4096 in the image.
 * Linked with -Wl,--wrap=arm_rfft_fast_init_f32, this takes its place: Codec 2's 2400/1600/1200 modes use only
 * size 512 (FFT_ENC and FFT_DEC), so it calls CMSIS-DSP's own size-512 initialisation and the linker drops the rest.
 * Codec 2's files are not changed. Any other size is refused, as the generic function refuses unknown sizes.
 */
#if defined(ENABLE_SPDR) // SPDR (sender since stage 3) and the timing image

#include "arm_math.h"

arm_status __wrap_arm_rfft_fast_init_f32(arm_rfft_fast_instance_f32 *S, uint16_t fftLen);

arm_status __wrap_arm_rfft_fast_init_f32(arm_rfft_fast_instance_f32 *S, uint16_t fftLen)
{
	if (fftLen == 512U)
	{
		return arm_rfft_fast_init_512_f32(S);
	}
	return ARM_MATH_ARGUMENT_ERROR;
}

#endif
