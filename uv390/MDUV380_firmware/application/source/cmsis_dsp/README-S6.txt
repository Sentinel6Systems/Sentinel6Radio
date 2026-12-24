CMSIS-DSP v1.18.0 (Apache-2.0, see LICENSE), for Sentinel6 SPDR: the FFT behind Codec 2's own -DFDV_ARM_MATH path.
Files from ARM's repository github.com/ARM-software/CMSIS-DSP at commit 4b6f2659 (tag v1.18.0), unchanged
(sha256 list: firmware/notes/CMSIS-DSP-SOURCE.md). Compiled only with SPDR_C2_TIMING=1 (Makefile).
arm_rfft_fast_init_f32 is wrapped (dmr_codec/spdr_cmsis_init.c) so that only the size-512 tables are linked.
