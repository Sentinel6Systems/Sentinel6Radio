// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// The DM-32UV's RSSI correction, for the signal bar and the levels shown only (hal_radio.h rssi_cal_db): the FD6818's own
// formula reads high behind this radio's front end. From the level of an empty channel: about -83 dBm on VHF, -103 and
// -100 dBm on UHF; a UV390 with nothing on the air reads about -125 dBm. The two bars match side by side
#ifndef DM32_RSSI_CAL_H
#define DM32_RSSI_CAL_H

#include "rf/fd6818/fd6818.h"

static const fd6818_rssi_cal_t dm32_rssi_cal[] = {
	{ 136, -42 }, { 174, -42 },
	{ 400, -22 }, { 434, -22 }, { 446, -25 }, { 480, -25 },
};
#define DM32_RSSI_CAL_N	((uint8_t)(sizeof(dm32_rssi_cal) / sizeof(dm32_rssi_cal[0])))

#endif
