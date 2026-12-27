# SPDX-License-Identifier: MIT AND GPL-3.0-or-later
# Copyright (c) 2026 The RadioFoundry Authors (MIT)
# Copyright (c) 2026 Sentinel6 Systems (changes, GPL-3.0-or-later)
#
# S6 feature set: the DM32 has the features of the UV390 S6 firmware, and no others.
# This source is for the release profile. The switches below are off in it; the image carries the profile's name as text
# (core/app/s6_profile.c)
S6_RELEASE ?= 1
ifeq ($(S6_RELEASE),1)
override CONFIG_DEBUGLINK := n
override CONFIG_DEBUGLINK_DMRIP := n
override CONFIG_DEBUG_MEM := n
override CONFIG_TASK_STACKS := n
override CONFIG_STUB_ENTRY := n
override CONFIG_CPS_FAST := n
override CONFIG_AUDIO_PROBE := n
override CONFIG_SATELLITE_TLE := n
override CONFIG_DIAG := n
override CONFIG_CRASH_LOG := n
override CONFIG_CRASH_SCREEN := n
override CONFIG_FAULT_TRACE := n
override CONFIG_S6_TX_TONES := n
override CONFIG_S6_PATH_TEST := n
override CONFIG_S6_TWO_SLOT := n
override CONFIG_VOICE_CAPTURE := n
S6_PROFILE := RELEASE
else
$(error only the release profile is in this source)
endif
# The fast codeplug protocol of the debug link: the S6 CPS does not use it
CONFIG_CPS_FAST ?= n
# Not on the UV390:
CONFIG_DMR_TRUNK ?= n
CONFIG_DMR_IP_GATEWAY ?= n
CONFIG_NET_PPP ?= n
CONFIG_NET_TCP ?= n
CONFIG_MDNS ?= n
CONFIG_TFTP ?= n
CONFIG_SNMP ?= n
CONFIG_DMR_CONTROL_STATION ?= n
CONFIG_NXDN ?= n
CONFIG_SFR ?= n
CONFIG_DMR_ROAMING ?= n
CONFIG_ZONE_SHARE ?= n
CONFIG_DMR_SMS ?= n
CONFIG_DMR_ARS ?= n
CONFIG_DMR_LRRP ?= n
CONFIG_DMR_UDP_COMPRESS ?= n
CONFIG_LANG_ES ?= n
# call alert, radio check: the UV390 neither sends nor answers them
CONFIG_DMR_SIGNALING ?= n
# The emergency alarm (a CSBK with the radio's ID, sent by a key or by itself after an alert) and the crash report (the
# crash record sent as a DMR message to a contact, in the clear): the UV390 1.5.0 has neither, and both send by
# themselves. Off, nothing but a press of PTT keys the radio on a DMR channel
CONFIG_DMR_EMERGENCY ?= n
CONFIG_CRASH_REPORT ?= n
# broadcast FM radio and air band AM receive: the UV390 has neither. Receive outside the TX bands stays (RX_EXT): the
# UV390 receives over its whole hardware range
CONFIG_BCAST_FM ?= n
CONFIG_AM_RX ?= n
# Talker alias: receive only
CONFIG_DMR_TALKER_ALIAS_TX ?= n
# Position on DMR channels: sent in the clear, as standard DMR does, when the setting asks for it and the radio has a
# position; nothing is sent without one. Never on an AES over. (SPDR sends its position encrypted only.)
CONFIG_DMR_GPS_TX ?= y
# Only a live GPS fix, by the one radio-wide setting: never a typed or stored position
CONFIG_DMR_GPS_TX_LIVE ?= y
# Also on AES channels, as on the UV390 ("You can allow position on encp DMR"). The position
# is in the clear there: DMR never encrypts the embedded LC
CONFIG_DMR_GPS_TX_AES ?= y
# SPDR, with its voice coder Codec 2 in whole numbers (core/spdr/spdr_c2fix.c: this processor has no floating point
# unit).
CONFIG_SPDR ?= y
# The S6 home screens and key roles
CONFIG_S6_HOME ?= y
CONFIG_S6_KEYS ?= y
# The zone scan as the UV390 1.5.0 has it: P1, the selected channel kept, PTT on the selected channel
CONFIG_S6_SCAN ?= y
MCU_DEFS += -DCONFIG_S6_TWO_SLOT=0
# Not wanted on either radio:
CONFIG_HOTSPOT ?= n
CONFIG_APRS ?= n
# Not reachable from the S6 screens, and the UV390 has none: satellite tracking.
# (CONFIG_DUAL_WATCH stays on: the second VFO, VFO B, is built with it)
CONFIG_SATELLITE_TLE ?= n
CONFIG_P25 ?= n
#
# DM-32UV feature defaults (config/features.mk lists them all). 880 KB of code space before the codec slot, so RAM is
# the limit: 211,456 B below the codec's RAM window (boards/dm32/memory.ld, docs/spec/hardware-dm32.md 17.1), the
# RTOS heap's 33 KB among them (freertos_board.h). Every feature the radio has hardware and glue for is on, and the
# image (P25, P25 trunking and NXDN among them) keeps about 920 B of it free: a feature that needs more RAM cuts some first, or shrinks the heap if
# tasks.heap_min_free shows room (tests/hil/test_task_stacks.py). The codec's encoder and decoder share one state block
# (platform/hrc7000/vocoder.c), which P25 borrows while it runs
# The host link runs on the programming cable's UART0; USB, PPP and TCP_CONNS follow the platform
# (platform/hrc7000/config.mk)
# The 240x320 panel at full resolution in 16 colors (display_dm32.c, board.mk). The 16x32 font is the large class's
# channel name; text is anti-aliased, and lists and labels are one size up (9x18)
CONFIG_FONT_XL ?= y
CONFIG_FONT_AA ?= y
# FONT_BIG (9x18) needs FONT_AA: off with it. S6 draws in Sentinel6 Mono, which has no 9x18
CONFIG_FONT_BIG ?= $(if $(filter y,$(CONFIG_S6_HOME)),n,$(CONFIG_FONT_AA))
# The bezel hides the panel's edges, in panel pixels: text 6 px from the left or right edge was still clipped on the
# radio, so 10 px left and right (the 8 px measured on the right leaves no more 8 px columns), 5 px top and bottom
CONFIG_DISPLAY_INSET_LEFT ?= 10
CONFIG_DISPLAY_INSET_RIGHT ?= 10
CONFIG_DISPLAY_INSET_TOP ?= 5
CONFIG_DISPLAY_INSET_BOTTOM ?= 5
# The frame buffer holds only the safe area inside those insets, 4 bits a pixel with each row rounded up to whole bytes:
# 220 x 310, 34,100 B at the defaults instead of the whole panel's 38,400. Nothing is drawn in the insets; the panel's
# own memory keeps their background. It is worked out here rather than written in board.mk because board.mk is read
# before this file, so a fixed number there fitted only the default insets: larger ones wasted RAM and smaller ones
# failed display_dm32.c's build-time check. tools/boards.py reads the number from MCU_DEFS, so it must be a literal
DM32_FB_BYTES := $(shell echo $$(( (240 - $(CONFIG_DISPLAY_INSET_LEFT) - $(CONFIG_DISPLAY_INSET_RIGHT) + 1) / 2 * \
	(320 - $(CONFIG_DISPLAY_INSET_TOP) - $(CONFIG_DISPLAY_INSET_BOTTOM)) )))
MCU_DEFS += -DGFX_FB_BYTES=$(DM32_FB_BYTES)u
# USRP voice over UDP: received audio alone is 352 B every 20 ms (about 17.6 KB/s before PPP, IP and UDP headers),
# more than the programming cable's 115200 baud PPP link carries (about 11.5 KB/s each way)
CONFIG_NET_USRP ?= n
# VOX: not tried on this radio, and S6 has none (the level is there for the mic bar, hal_power_t.mic_level)
CONFIG_VOX ?= n
# The platform's three TCP connections; a fourth costs about 1.4 KB of main RAM. ci's maximal configuration has
# every switch but USB and USB_NETWORK (platform/hrc7000/config.mk), and NAND_STORAGE (below), and keeps about
# 520 B free
BOARD_UNSUPPORTED += NAND_STORAGE	# the data flash is SPI NOR, GD25Q128 class (docs/spec/hardware-dm32.md 10)
# What the hardware can do but this radio's driver or glue doesn't yet (docs/build-config.md, "Unsupported, not
# written, unconfirmed"): off by default, and off in ci's maximal configuration too
BOARD_NOT_WRITTEN += VOX	# not tried on this radio
BOARD_NOT_WRITTEN += AUDIO_PROBE	# no board.audio_tap yet
BOARD_NOT_WRITTEN += NET_USRP	# USRP's 8 kHz PCM both ways needs more than the host link's 115200 baud
BOARD_UNSUPPORTED += SPEAKER_SELECT	# no speaker besides the one in the radio
# Bench knobs, both on the classic RF section: DM32_DMR_AF_RX_GAIN (radio_dm32.c: the modem's AF receive gain, RF_MODE
# bits 23:16, 0-255) and DM32_DMR_AF_LEVEL (the FD6818's AF level into the modem in DMR, 0x48 bits 3:0, 0-15; the
# driver's FD6818_DMR_AF_LEVEL). A value out of range stops the build
ifneq ($(DM32_DMR_AF_RX_GAIN),)
MCU_DEFS += -DDM32_DMR_AF_RX_GAIN=$(DM32_DMR_AF_RX_GAIN)
endif
ifneq ($(DM32_DMR_AF_LEVEL),)
MCU_DEFS += -DFD6818_DMR_AF_LEVEL=$(DM32_DMR_AF_LEVEL)
endif
