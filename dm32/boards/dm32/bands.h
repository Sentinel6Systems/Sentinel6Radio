// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The DM-32UV's frequency ranges (board_t.bands), apart from board.c so that a host test reads the same table
static const band_t bands[] = {
	{ 136000000, 174000000, true },
	{ 400000000, 480000000, true },
#if CONFIG_AM_RX
	{ 108000000, 136000000, false },	// the air band, AM receive only (docs/spec/airband-and-broadcast.md 3)
#endif
#if CONFIG_BCAST_FM
	{ 65000000, 108000000, false },		// the broadcast band, on the RDA5807M (airband-and-broadcast.md 4)
#endif
#if CONFIG_RX_EXT
	// Receive only past the rated bands, while the user turns it on (in the S6 firmware always): the FD6818 band table
	// (hardware-dm32.md 8.3), without a gap from 16 to 740 MHz. Keep these last, BOARD_RX_EXT_COUNT of them
#if !CONFIG_AM_RX
	{ 108000000, 136000000, false },	// no AM in this build: FM and DMR on the FD6818, as in the ranges below
#endif
#if !CONFIG_BCAST_FM
	{ 65000000, 108000000, false },		// no broadcast receiver in this build: the same
#endif
	{ 16000000, 65000000, false },
	{ 174000000, 400000000, false },
	{ 480000000, 740000000, false },
#endif
};
#define BOARD_RX_EXT_COUNT	(3 + (CONFIG_AM_RX ? 0 : 1) + (CONFIG_BCAST_FM ? 0 : 1))
