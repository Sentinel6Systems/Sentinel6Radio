// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
	.caps = CAP_KEYPAD | CAP_ENCODER | CAP_BEEP_NOT_IN_FM_TX | (CONFIG_GPS ? CAP_GPS : 0) | (CONFIG_DMR ? CAP_DMR | CAP_BEEP_NOT_ON_AIR : 0) |
		(CONFIG_AM_RX ? CAP_AM_RX : 0) | (CONFIG_BCAST_FM ? CAP_BCAST_FM : 0),
	.bands = bands,
	.band_count = sizeof(bands) / sizeof(bands[0]),
#if CONFIG_RX_EXT
#ifdef BOARD_RX_EXT_COUNT
	.rx_ext_count = BOARD_RX_EXT_COUNT,
#else
	.rx_ext_count = 3,
#endif
	.rx_ext_on = &rx_ext_on,
#endif
	.power_count = sizeof(power_names) / sizeof(power_names[0]),
	.power_names = power_names,
#if CONFIG_S6_CODEPLUG
	.s6_power = s6_power,
#endif
#if CONFIG_S6_TONES
	// The percent shown is the UV390's measured table (100 % at 8.25 V, 0 % at 6.9 V: s6_battery.c), a two-cell pack
	// as this one. The radio switches itself off under 6.2 V (the
	// maker's low battery level, docs/spec/hardware-dm32.md 3.7, and the UV390's own limit), and while it sends and
	// 3 s after under 5.8 V: the UV390's value, above the maker's 5.5 V power-off
	.s6_batt_off_mv = 6200,
	.s6_batt_off_tx_mv = 5800,
#endif
	.power_default = 1,	// low
	.display = &dm32_display,
	.input = &dm32_input,
	.keymap = keymap,
	.keymap_len = sizeof(keymap) / sizeof(keymap[0]),
	.side_keys = side_keys,
	.side_key_names = side_key_names,
	.side_key_count = sizeof(side_keys),
	.home_keys = home_keys,
	.home_key_names = home_key_names,
	.home_key_count = sizeof(home_keys),
	.radio = &dm32_radio,
	.power = &board_power,
	.flash = &hrc_flash_spi0,
#if CONFIG_DIAG
	.diag_line = dm32_diag_line,
	.diag_reset = dm32_diag_reset,
#endif
#if CONFIG_DMR
	.dmr = &hrc_dmr,
	.audio = &hrc_audio_pcm,
	.vocoder = &hrc_vocoder,
#if CONFIG_AIR
	.air = &hrc_air,		// the physical layer and the receive copy (modem-hrc7000.md 10)
#endif
#endif
#if CONFIG_APRS_AFSK
	.afsk = &hrc_afsk,
#endif
#if CONFIG_HOSTLINK
	.host_port = &hrc_host_uart_stream,
#endif
#if CONFIG_NET_PPP
	.netif = &hostlink_ppp_netif,	// IPv4 over PPP on the programming cable's UART (docs/spec/ppp.md)
#endif
#if CONFIG_GPS
	.gps = &hrc_gps,	// CAP_GPS: the module is fitted, but say so only once it has been heard
#endif
	.system = &hrc_system,
	.chip_reg = dm32_chip_reg,
	.hw_line = dm32_hw_line,
#if CONFIG_DEBUGLINK
	.view_line = dm32_view_line,
#endif
#if CONFIG_BCAST_FM
	.bcast = &rda5807m_hal,
#endif
