# Build Phantom for TYT MD-UV390 10W using the Plus-derived 10W hardware path.
# User reports this configuration already runs on their non-Plus MD-UV390.
TARGET   = phantom-uv380-5w
BUILD    = build
CROSS    = arm-none-eabi-
CC       = $(CROSS)gcc
OBJCOPY  = $(CROSS)objcopy
SIZE     = $(CROSS)size

CPU   = -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
GITVERSION := $(shell git rev-parse --short HEAD 2>/dev/null || echo UNKNOWN)
DEFS  = -DGITVERSION=$(GITVERSION) -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MDUV380 -DHAS_ANALOG_METER -DNDEBUG
INCS  = -I. -ICore/Inc \
        -IDrivers/CMSIS/Device/ST/STM32F4xx/Include -IDrivers/CMSIS/Include \
        -IDrivers/STM32F4xx_HAL_Driver/Inc -IDrivers/STM32F4xx_HAL_Driver/Inc/Legacy \
        -IMiddlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc \
        -IMiddlewares/ST/STM32_USB_Device_Library/Core/Inc \
        -IMiddlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2 \
        -IMiddlewares/Third_Party/FreeRTOS/Source/include \
        -IMiddlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F \
        -IUSB_DEVICE/App -IUSB_DEVICE/Target -Iapplication/include

# ---------------------------------------------------------------------------
# Build flags
#
# Plain `make` is the release build: DMRA AES-256 encrypted voice is always compiled in, and (Sentinel6 1.3.25)
# the TA2TWC screens and ENABLE_FAST_SCAN are on, as in every image since 1.3.17. A flag is on only when set to 1
# on the command line or by the profile, e.g.
# `make ENABLE_FAST_SCAN=1`, or through a named profile, `make PROFILE=full`. The RAM
# cost of each flag and the measured headroom of each profile are in BUILD.md.
#
# Feature flags (user-facing, each one a switch so a build without it is unchanged):
#
#   ENABLE_FAST_SCAN       Faster ANALOG scanning: adds sub-30 ms steps (20/15/10/6 ms) to
#                          the "Scan dwell time" setting, selectable on the radio and via
#                          CHIRP. Digital scanning is unchanged (it takes the larger of this
#                          and its own DMR timeslot minimum).
#   Sentinel6 1.3.24: ENABLE_DMR_DATA (DMR SMS), ENABLE_DUAL_SCREEN and ENABLE_REMOTE_PROVISION are gone, with
#                          their sources (never in a release image).
#   ENABLE_SPDR            Sentinel6 SPDR, the Codec 2 privacy mode. Under
#                          construction: in no profile and off in every release until the
#                          on-air tests pass. Step 1: the bit builder only (crypto/spdr_core.c).
#   ENABLE_TA2TWC_SCREENS  Sentinel6 1.3.25: always on, in every profile (the classic screens are gone; a build
#                          without it no longer exists). The TA2TWC screens (josephddt/OpenGD77-TA2TWC): redesigned Channel
#                          home screen with the S-meter, dBm, signal quality, battery voltage,
#                          temperature and a signal history, caller and TX screens, telemetry
#                          lines on the VFO screen, a dark default theme and compact 9-line
#                          menus.
#
# Dev flags (bench and diagnostics; never in a release image):
#
#   ENABLE_SPECTRUM        Swept-RSSI receiver driven over USB and
#                          the VFO sweep waterfall. NOT an SDR: the AT1846S has no IQ output,
#                          only an RSSI register.
#   ENABLE_SCAN_PROFILER   DWT scan-step profiler (CPS 0xA9). Costs 544
#                          bytes of RAM for the slot table, so it is separate from
#                          ENABLE_SPECTRUM, which it REQUIRES (the implementation lives in
#                          spectrum.c).
#   ENABLE_KEY_INJECTION   USB display mirror + remote key injection (fbmirror.py / rkey.py),
#                          lets a PC drive the UI, read the framebuffer and enter DFU.
#   ENABLE_GPS_NMEA_LOG    GPS NMEA logging to SPI flash (defines LOG_GPS_DATA). Its 4 KB
#                          NMEARecordingBuffer is the single largest optional SRAM user, and
#                          the buffer's .data placement also adds 4 KB of zeros to the image.
#   DMR_AES_DIAG_RX        AES RX event ring + one-superframe raw-burst capture, read over
#                          USB. State lives in CCM.
#   DMR_AES_DIAG_PATTERN   TX diagnostic: inject known AMBE parameters instead of voice.
#   DMR_AES_DIAG_ENCPAT    TX diagnostic: constant known plaintext, then encrypted.
#   SPDR_C2_TIMING         TEST-ONLY image: Codec 2 (application/source/codec2, LGPL-2.1) and its
#                          timing test (dmr_codec/spdr_c2_timing.c, USB 0xB2 / 0xB3).
#                          Needs ENABLE_SPDR=1. Never in a release image.
#   Clock (Sentinel6 1.3.16): the processor runs at 144 MHz in every build (S6_CLK_144 is defined: every bus
#                          divider doubled so each peripheral clock stays as it is, USB 48 MHz, 4 flash wait
#                          states, TIM1 and the FreeRTOS tick kept at their rates, display bus and bit-banged
#                          HR-C6000 SPI kept at least as slow as at 72 MHz, settling loops doubled; power save
#                          still drops to 24 MHz). Tested on a radio with the Codec 2 timing image.
#   S6_CLK_72              with SPDR_C2_TIMING only, TEST-ONLY: the old 72 MHz clock, for comparison images.
#   S6_NO_TX               with SPDR_C2_TIMING only, TEST-ONLY: the image never transmits (TX inhibit forced on
#                          in RAM, radioSetTx and radioFastTx refuse).
#
# Build profiles (PROFILE=<name>); `make profiles` lists them:
#
#   release    (default) ENABLE_FAST_SCAN ENABLE_TA2TWC_SCREENS: the image that is shipped (Sentinel6 1.3.25)
#   full       every feature flag (ENABLE_FAST_SCAN ENABLE_TA2TWC_SCREENS), the same as release
#   dev-sweep  ENABLE_SPECTRUM ENABLE_FAST_SCAN ENABLE_KEY_INJECTION  -- sweep / waterfall bench
#   dev-prof   ENABLE_SPECTRUM ENABLE_SCAN_PROFILER ENABLE_KEY_INJECTION  -- scanprof.py
#   dev-aes    DMR_AES_DIAG_RX ENABLE_KEY_INJECTION  -- AES RX diagnostics
#   dev-gps    ENABLE_GPS_NMEA_LOG
#
# There is no "everything" profile. Since the notification save buffer shrank to an 80-row
# band and the AMBE codec state moved to CCM (2026-10-24), every flag combination links
# (all flags: 14,756 B SRAM spare, "full" profile: 15,556 B SRAM / 6,920 B CCM spare), but the
# dev flags are still meant to be enabled one at a time on top of a feature profile.
# ---------------------------------------------------------------------------
FEATURE_FLAGS = ENABLE_FAST_SCAN ENABLE_TA2TWC_SCREENS ENABLE_SPDR
DEV_FLAGS     = ENABLE_SPECTRUM ENABLE_SCAN_PROFILER ENABLE_KEY_INJECTION ENABLE_GPS_NMEA_LOG \
                DMR_AES_DIAG_RX DMR_AES_DIAG_PATTERN DMR_AES_DIAG_ENCPAT S6_TEST_FORCE_LATE SPDR_C2_TIMING S6_RNG_DIAG
# Sentinel6: OPEN_CODEC=1 builds the open AMBE+2 compatible codec (dmr-vocoder, in
# application/source/dmr_codec/openvocoder) into the firmware in place of the calls into TYT's
# codec. The codec slot stays reserved and unused, so the layout does not change. Without the
# flag those sources are not compiled and the build is the same as before.
# OPEN_CODEC_DIAG=1 (with OPEN_CODEC=1) adds measurements of the codec for trial images:
# encode and decode time, late voice bursts, stack. Read over USB.
CODEC_FLAGS   = OPEN_CODEC OPEN_CODEC_DIAG
ALL_FLAGS     = $(FEATURE_FLAGS) $(DEV_FLAGS) $(CODEC_FLAGS)
PROFILES      = release full dev-sweep dev-prof dev-aes dev-gps

PROFILE ?= release
# Sentinel6 1.3.25: the TA2TWC screens in every build (the classic drawing is gone)
override ENABLE_TA2TWC_SCREENS = 1
ifeq ($(PROFILE),release)
ENABLE_FAST_SCAN = 1
# Sentinel6 1.3.33 (SPDR in the normal 1.3.X builds from the first build that can call): SPDR on.
# SPDR stays on. The on-air hold: 1.5.0 is not released until the on-air tests pass.
ENABLE_SPDR = 1
else ifeq ($(PROFILE),full)
ENABLE_FAST_SCAN = 1
ENABLE_TA2TWC_SCREENS = 1
else ifeq ($(PROFILE),dev-sweep)
ENABLE_SPECTRUM = 1
ENABLE_FAST_SCAN = 1
ENABLE_KEY_INJECTION = 1
else ifeq ($(PROFILE),dev-prof)
ENABLE_SPECTRUM = 1
ENABLE_SCAN_PROFILER = 1
ENABLE_KEY_INJECTION = 1
else ifeq ($(PROFILE),dev-aes)
DMR_AES_DIAG_RX = 1
ENABLE_KEY_INJECTION = 1
else ifeq ($(PROFILE),dev-gps)
ENABLE_GPS_NMEA_LOG = 1
else
$(error Unknown PROFILE '$(PROFILE)'. Known profiles: $(PROFILES))
endif

# Dependencies between flags, checked here so a wrong combination fails in one line instead
# of deep inside a compile.
ifeq ($(ENABLE_SCAN_PROFILER),1)
ifneq ($(ENABLE_SPECTRUM),1)
$(error ENABLE_SCAN_PROFILER=1 needs ENABLE_SPECTRUM=1: the profiler is implemented in spectrum.c)
endif
endif
ifeq ($(OPEN_CODEC_DIAG),1)
ifneq ($(OPEN_CODEC),1)
$(error OPEN_CODEC_DIAG=1 needs OPEN_CODEC=1: it measures the open codec)
endif
endif
# Sentinel6 1.3.55: S6_RNG_DIAG=1 is the TEST-ONLY random generator image:
# 'C' 0xD7 gives draws over USB. It never transmits (S6_NO_TX=1 is required), is run
# once on a test radio, and is never installed for use.
ifeq ($(S6_RNG_DIAG),1)
ifneq ($(S6_NO_TX),1)
$(error S6_RNG_DIAG=1 needs S6_NO_TX=1: the random generator image never transmits)
endif
ifneq ($(ENABLE_SPDR),1)
$(error S6_RNG_DIAG=1 needs ENABLE_SPDR=1: it draws through the SPDR generator code)
endif
ifeq ($(SPDR_C2_TIMING),1)
$(error S6_RNG_DIAG=1 and SPDR_C2_TIMING=1: one test image at a time)
endif
endif
ifeq ($(SPDR_C2_TIMING),1)
ifneq ($(ENABLE_SPDR),1)
$(error SPDR_C2_TIMING=1 needs ENABLE_SPDR=1)
endif
else
ifneq ($(S6_CLK_72),)
$(error S6_CLK_72 is for the TEST-ONLY timing images only: it needs SPDR_C2_TIMING=1)
endif
ifneq ($(S6_NO_TX),)
ifneq ($(S6_RNG_DIAG),1)
$(error S6_NO_TX is for TEST-ONLY images only: it needs SPDR_C2_TIMING=1 or S6_RNG_DIAG=1 (1.3.55))
endif
endif
endif
ifneq ($(S6_CLK_144)$(S6_FLASH_WS2)$(S6_TX_TEST),)
$(error S6_CLK_144, S6_FLASH_WS2 and S6_TX_TEST are gone since 1.3.16: 144 MHz is the standard clock, S6_CLK_72=1 gives the old one)
endif
ifeq ($(DMR_AES_DIAG_PATTERN)$(DMR_AES_DIAG_ENCPAT),11)
$(error DMR_AES_DIAG_PATTERN and DMR_AES_DIAG_ENCPAT are mutually exclusive TX diagnostics)
endif

ENABLED_FLAGS = $(strip $(foreach f,$(ALL_FLAGS),$(if $(filter 1,$($(f))),$(f))))
DEFS += $(addprefix -D,$(ENABLED_FLAGS))
ifeq ($(S6_CLK_72),1)
DEFS += -DS6_CLK_72
else
DEFS += -DS6_CLK_144 -DS6_BUSY_LOOP_SCALE=2
endif
ifeq ($(S6_NO_TX),1)
DEFS += -DS6_NO_TX
endif

# RAM headroom floors, checked after every link (see the size report; 134697852 = 0x0807537C,
# the fixed AMBE codec slot). SRAM below the floor
# means the main stack and the libc heap are being squeezed: the linker only reserves
# 0x400 + 0x200 bytes for them. `make RAM_FLOOR=0` to look at an over-full build anyway.
RAM_FLOOR ?= 1024
CCM_FLOOR ?= 0

# REPRODUCIBLE=1 pins the compiled-in build date and time to the commit time, so two builds of
# one commit are byte-identical (the firmware-info screen then shows the commit time).
# Pass the same GITVERSION=<hash> as well when comparing trees at different commits.
ifeq ($(REPRODUCIBLE),1)
export SOURCE_DATE_EPOCH ?= $(shell git log -1 --format=%ct 2>/dev/null || echo 0)
endif

CFLAGS  = $(CPU) $(DEFS) $(INCS) -Os -g3 -ffunction-sections -fdata-sections -Wall -MMD -MP
LDSCRIPT = STM32F405VGTX_FLASH.ld
LDFLAGS = $(CPU) -T$(LDSCRIPT) --specs=nano.specs -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(TARGET).map -lc -lm -lnosys
ifeq ($(ENABLE_SPDR),1)
# Sentinel6 SPDR (stage 3: the sender; before it, the timing image only): Codec 2's fast powf for Codec 2's post filter (dmr_codec/spdr_powf.c), the size-512-only real FFT
# set-up (dmr_codec/spdr_cmsis_init.c); see those files. (v6's sinf/cosf wrapper gave no gain on the radio and
# is gone since 1.3.16.)
LDFLAGS += -Wl,--wrap=powf -Wl,--wrap=arm_rfft_fast_init_f32
endif

C_SRCS   = $(sort $(shell find Core Drivers Middlewares USB_DEVICE application -name *.c ! -name languages_builder.c ! -name *_template.c))
ASM_SRCS = Core/Startup/startup_stm32f405vgtx.s
ASM_SRCS_S = $(sort $(shell find application -name *.S))
# Sentinel6 1.3.24: the sources that were kept but not compiled (hotspot, APRS, satellite, voice prompts, the
# Advanced menus, 1.3.5 to 1.3.17) are gone from the tree, with their stubs (s6_removed.c).
OPEN_CODEC_DIR = application/source/dmr_codec/openvocoder
ifneq ($(OPEN_CODEC),1)
C_SRCS := $(filter-out $(OPEN_CODEC_DIR)/%,$(C_SRCS))
else
ifeq ($(wildcard $(OPEN_CODEC_DIR)/ambe.h),)
$(error OPEN_CODEC=1 needs the folder $(OPEN_CODEC_DIR), which is not part of this source)
endif
endif
# Sentinel6 SPDR: Codec 2 1.2.0 (LGPL-2.1, unchanged files) is compiled only with ENABLE_SPDR=1 (since stage 3
# the SPDR sender's encoder, dmr_codec/spdr_c2_tx.c; before that the Codec 2 timing test image only), with its own flags: only the 3200, 2400, 1600 and 1200 modes, no fused multiply-add and
# single-precision constants (the PC reference codec2_expected_sp.sha256 is built the same way), its allocations into the timing test's fixed area, -O2 (v6's
# -O3 gave no gain on the radio),
# and no warnings checked in its files.
CODEC2_DIR = application/source/codec2
# CMSIS-DSP v1.18.0 (Apache-2.0, unchanged files): the FFT behind Codec 2's own -DFDV_ARM_MATH path, ENABLE_SPDR=1 only.
CMSIS_DSP_DIR = application/source/cmsis_dsp
CMSIS_DSP_INCS = -I$(CMSIS_DSP_DIR)/Include -I$(CMSIS_DSP_DIR)/PrivateInclude
ifneq ($(ENABLE_SPDR),1)
C_SRCS := $(filter-out $(CODEC2_DIR)/% $(CMSIS_DSP_DIR)/%,$(C_SRCS))
endif
# Sentinel6 SPDR stage 3: RadioFoundry ambeFec (MIT, unchanged files, see radiofoundry/README-S6.txt), only with
# ENABLE_SPDR=1; its folder is on the include path of SPDR's own voice file only.
RADIOFOUNDRY_DIR = application/source/radiofoundry
ifneq ($(ENABLE_SPDR),1)
C_SRCS := $(filter-out $(RADIOFOUNDRY_DIR)/%,$(C_SRCS))
endif
CODEC2_FLAGS = -O2 -ffp-contract=off -fsingle-precision-constant -D__EMBEDDED__ -DNDEBUG -DCODEC2_MODE_EN_DEFAULT=0 -DCODEC2_MODE_2400_EN=1 \
               -DCODEC2_MODE_1600_EN=1 -DCODEC2_MODE_1200_EN=1 -DCODEC2_MODE_3200_EN=1 -I$(CODEC2_DIR) -DFDV_ARM_MATH $(CMSIS_DSP_INCS)
OBJS = $(addprefix $(BUILD)/,$(C_SRCS:.c=.o)) $(addprefix $(BUILD)/,$(ASM_SRCS:.s=.o)) $(addprefix $(BUILD)/,$(ASM_SRCS_S:.S=.o))
DEPS = $(OBJS:.o=.d)

.DEFAULT_GOAL := rebuild
LINKERDATA_BIN = application/source/linkerdata/codec_bin_section_1.bin
$(LINKERDATA_BIN):
	head -c 297904 /dev/zero | tr '\000' '\377' > $@

$(BUILD)/application/source/dmr_codec/codec_bin.o: $(LINKERDATA_BIN)

# The open codec is built for speed (-O2: the encoder has to finish well inside a 20 ms frame),
# and its 8 KB work area goes into CCM RAM.
$(BUILD)/$(OPEN_CODEC_DIR)/%.o: CFLAGS := $(filter-out -Os,$(CFLAGS)) -O2 '-DAMBE_SCRATCH_ATTR=__attribute__((section(".ccmram")))'

$(BUILD)/$(CODEC2_DIR)/%.o: CFLAGS := $(filter-out -Os -Wall,$(CFLAGS)) $(CODEC2_FLAGS) -w \
	-Dmalloc=codec2_malloc -Dcalloc=codec2_calloc -Dfree=codec2_free
$(BUILD)/application/source/crypto/spdr_voice.o: CFLAGS := $(CFLAGS) -I$(RADIOFOUNDRY_DIR)
$(BUILD)/application/source/crypto/spdr_rx.o: CFLAGS := $(CFLAGS) -I$(RADIOFOUNDRY_DIR)
$(BUILD)/application/source/dmr_codec/spdr_c2_tx.o: CFLAGS := $(CFLAGS) -I$(CODEC2_DIR)
$(BUILD)/application/source/dmr_codec/spdr_c2_timing.o: CFLAGS := $(filter-out -Os,$(CFLAGS)) $(CODEC2_FLAGS)
$(BUILD)/$(CMSIS_DSP_DIR)/%.o: CFLAGS := $(filter-out -Os -Wall,$(CFLAGS)) -O2 -ffp-contract=off -fsingle-precision-constant \
	$(CMSIS_DSP_INCS) -w
# The wrappers do float arithmetic that must round as on the PC reference build: no fused multiply-add.
$(BUILD)/application/source/dmr_codec/spdr_powf.o: CFLAGS := $(CFLAGS) -ffp-contract=off
$(BUILD)/application/source/dmr_codec/spdr_cmsis_init.o: CFLAGS := $(CFLAGS) $(CMSIS_DSP_INCS)
all: $(BUILD)/$(TARGET).bin $(BUILD)/$(TARGET).hex

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.s
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -c $< -o $@

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -I. -Iapplication -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJS)
	$(CC) $(OBJS) $(LDFLAGS) -o $@
	@$(SIZE) -A $@ | awk -v flags="$(if $(ENABLED_FLAGS),$(ENABLED_FLAGS),none)" \
	    -v ramfloor=$(RAM_FLOOR) -v ccmfloor=$(CCM_FLOOR) ' \
	  /^\.(isr_vector|text|rodata|data|bss|ccmram|_user_heap_stack|codec_bin_section_1) /{sz[$$1]=$$2; ad[$$1]=$$3} \
	  END { code = sz[".isr_vector"] + sz[".text"] + sz[".rodata"]; \
	        gap  = 134697852 - ad[".codec_bin_section_1"]; \
	        ram  = sz[".data"] + sz[".bss"] + sz["._user_heap_stack"]; \
	        ccm  = sz[".ccmram"]; \
	        printf "size report  flags: %s\n", flags; \
	        printf "  code  %7d bytes, %7d bytes free before the codec slot\n", code, gap; \
	        printf "  SRAM  %7d of 131072 bytes, %6d spare (floor %d)\n", ram, 131072 - ram, ramfloor; \
	        printf "  CCM   %7d of  65536 bytes, %6d spare (floor %d)\n", ccm, 65536 - ccm, ccmfloor; \
	        bad = 0; \
	        if (131072 - ram < ramfloor) { printf "ERROR: SRAM headroom below RAM_FLOOR\n"; bad = 1 } \
	        if (65536 - ccm < ccmfloor)  { printf "ERROR: CCM headroom below CCM_FLOOR\n";  bad = 1 } \
	        if (gap < 0)                 { printf "ERROR: code overlaps the AMBE codec slot\n"; bad = 1 } \
	        exit bad }' || { rm -f $@; exit 1; }

$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/$(TARGET).hex: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

profiles:
	@echo $(PROFILES)

flags:
	@echo $(if $(ENABLED_FLAGS),$(ENABLED_FLAGS),none)

clean:
	rm -rf $(BUILD)

# Always discard prior objects before a deliberate full rebuild.
rebuild: clean
	$(MAKE) all

.PHONY: all clean rebuild profiles flags

-include $(DEPS)
