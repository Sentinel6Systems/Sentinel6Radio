/* -*- coding: windows-1252-unix; -*- */
/*
 * Copyright (C) 2019-2025 Roger Clark, VK3KYY / G4KYF
 *
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
 *    in the documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * 4. Use of this source code or binary releases for commercial purposes is strictly forbidden. This includes, without limitation,
 *    incorporation in a commercial product or incorporation into a product or project which allows commercial use.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
 * USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */
/*
 * Translators:
 *
 *
 * Rev:
 */
#ifndef USER_INTERFACE_LANGUAGES_ENGLISH_H_
#define USER_INTERFACE_LANGUAGES_ENGLISH_H_
/********************************************************************
 *
 * VERY IMPORTANT.
 * This file should not be saved with UTF-8 encoding
 * Use Notepad++ on Windows with ANSI encoding
 * or emacs on Linux with windows-1252-unix encoding
 *
 ********************************************************************/
#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
__attribute__((section(".upper_text")))
#endif
const stringsTable_t englishLanguage =
{
.magicNumber                            = { LANGUAGE_TAG_MAGIC_NUMBER, LANGUAGE_TAG_VERSION },
.LANGUAGE_NAME 				= "English", // MaxLen: 16
.menu					= "Menu", // MaxLen: 16
.zone					= "Zone", // MaxLen: 16
.rssi					= "RSSI", // MaxLen: 16
.battery				= "Battery", // MaxLen: 16
.contacts				= "Contacts", // MaxLen: 16
.options				= "Options", // MaxLen: 16
.language				= "Language", // MaxLen: 16
.built					= "Built", // MaxLen: 16
.zones					= "Zones", // MaxLen: 16
.keypad					= "Keypad", // MaxLen: 12 (with .ptt)
.ptt					= "PTT", // MaxLen: 12 (with .keypad, .mode)
.locked					= "Locked", // MaxLen: 15
.press_sk2_plus_star			= "Press SK2 + *", // MaxLen: 16
.to_unlock				= "to unlock", // MaxLen: 16
.unlocked				= "Unlocked", // MaxLen: 15
.error					= "ERROR", // MaxLen: 8
.rx_only				= "RX Only", // MaxLen: 14
.timeout				= "TIMEOUT", // MaxLen: 8
.contact 				= "Contact", // MaxLen: 15
.accept_call				= "Return call to", // MaxLen: 16
.private_call				= "Private Call", // MaxLen: 16
.squelch				= "Squelch", // MaxLen: 8
.quick_menu 				= "Quick Menu", // MaxLen: 16
.filter					= "Filter", // MaxLen: 7 (with ':' + settings: .none, "CC", "CC,TS", "CC,TS,TG")
.all_channels				= "All Channels", // MaxLen: 16
.gotoChannel				= "Goto",  // MaxLen: 11 (" 1024")
.scan					= "Scan", // MaxLen: 16
.vfoToChannel				= "VFO --> Channel", // MaxLen: 16
.vfoToNewChannel			= "VFO --> New Chan", // MaxLen: 16
.group					= "Group", // MaxLen: 16 (with .type)
.private				= "Private", // MaxLen: 16 (with .type)
.all					= "All", // MaxLen: 16 (with .type)
.type					= "Type", // MaxLen: 16 (with .type)
.timeSlot				= "Time Slot", // MaxLen: 16 (plus ':' and  .none, '1' or '2')
.none					= "None", // MaxLen: 16 (with .timeSlot, "Rx CTCSS:" and ""Tx CTCSS:", .filter/.mode/.dmr_beep)
.duplicate				= "Duplicate", // MaxLen: 16
.tg					= "TG",  // MaxLen: 8
.pc					= "PC", // MaxLen: 8
.ts					= "TS", // MaxLen: 8
.mode					= "Mode",  // MaxLen: 12
.n_a					= "N/A",// MaxLen: 16 (with ':' * .colour_code)
.bandwidth				= "BW", // MaxLen: 16 (with ':' + .n_a, "25kHz" or "12.5kHz")
.tot					= "TOT", // MaxLen: 16 (with ':' + .off or 15..3825)
.off					= "Off", // MaxLen: 16 (with ':' + .timeout_beep, .band_limits, aprs_decay)
.yes					= "Yes", // MaxLen: 16 (with ':' + .zone_skip, .all_skip)
.no					= "No", // MaxLen: 16 (with ':' + .zone_skip, .all_skip, .aprs_decay)
.on					= "On", // MaxLen: 16 (with ':' + .band_limits)
.dmr_cc_scan				= "CC Filter", // MaxLen: 12 (with ':' + settings: .on or .off).
.brightness				= "Day Bright", // MaxLen: 16 (with ':' + 0..100 + '%')
.contrast				= "Contrast", // MaxLen: 16 (with ':' + 12..30)
.yes___in_uppercase			= "YES", // MaxLen: 8 (choice above green/red buttons)
.no___in_uppercase			= "NO", // MaxLen: 8 (choice above green/red buttons)
.DISMISS				= "DISMISS", // MaxLen: 8 (choice above green/red buttons)
.hold					= "Hold", // MaxLen: 16 (with ':' + .scan_mode)
.pause					= "Pause", // MaxLen: 16 (with ':' + .scan_mode)
.list_empty				= "List empty", // MaxLen: 16
.delete_contact_qm			= "Delete contact?", // MaxLen: 16
.contact_deleted			= "Contact deleted", // MaxLen: 16
.contact_used				= "Contact used", // MaxLen: 16
.in_tg_list				= "in TG list", // MaxLen: 16
.select_tx				= "Select TX", // MaxLen: 16
.edit_contact				= "Edit Contact", // MaxLen: 16
.delete_contact				= "Delete Contact", // MaxLen: 16
.group_call				= "Group Call", // MaxLen: 16
.all_call				= "All Call", // MaxLen: 16
.tone_scan				= "Tone scan", // MaxLen: 16
.low_battery				= "LOW BATTERY !!!", // MaxLen: 16
.Auto					= "Auto", // MaxLen 16 (with .mode + ':', .mode)
.manual					= "Manual",  // MaxLen 16 (with .mode + ':', .mode)
.stop					= "Stop", // Maxlen 16 (with ':' + .scan_mode/.dmr_beep)
.new_channel				= "New channel", // MaxLen: 16, leave room for a space and four channel digits after
.start					= "Start", // MaxLen 16 (with ':' + .dmr_beep)
.both					= "Both", // MaxLen 16 (with ':' + .dmr_beep)
.silent                                 = "Silent", // Maxlen 16 (with ':' + audio_prompt)
.beep					= "Beep", // Maxlen 16 (with ':' + audio_prompt)
.talkaround 				= "Talkaround", // Maxlen 16 (with ':' + .on , .off or .n_a)
.APRS 					= "APRS", // Maxlen 16 (with ':' + .transmitTalkerAliasTS1 or transmitTalkerAliasTS2)
.dmr_filter				= "DMR Filter",// MaxLen: 12 (with ':' + settings: "TG" or "Ct" or "TGL")
.talker					= "Talker",
.dmr_ts_filter				= "TS Filter", // MaxLen: 12 (with ':' + settings: .on or .off)
.dtmf_contact_list			= "FM DTMF contacts", // Maxlen: 16
.set_quickkey				= "Set Quickkey", // MaxLen: 16
.info					= "Ch Info", // MaxLen: 16 (with ':' + .off or .ts or .pwr or .both)
.temperature				= "Temperature", // MaxLen: 16 (with ':' + .celcius or .fahrenheit)
.seconds				= "seconds",
.pin_code				= "Pin Code",
.please_confirm				= "Please confirm", // MaxLen: 15
.vfo_freq_bind_mode			= "Freq. Bind",
.overwrite_qm				= "Overwrite ?", //Maxlen: 14 chars
.buttons				= "Buttons",
.low					= "Low",
.high					= "High",
.name					= "Name",
.carrier				= "Carrier",
.zone_empty 				= "Zone empty", // Maxlen: 12 chars.
.time					= "Time",
.hours					= "Hours",
.minutes				= "Minutes",
.satellite				= "Satellite",
.location				= "Location",
.date					= "Date",
.suspend				= "Suspend",
.pass					= "Pass", // For satellite screen
.elevation				= "El",
.predicting				= "Predicting",
.maximum				= "Max",
.satellite_short		= "Sat",
.UTC					= "UTC",
.symbols				= "NSEW", // symbols: N,S,E,W
.gps					= "GPS",
.auto_power_off				= "Auto Off", // MaxLen: 16 (with ':' + __._h or .no)
.gps_acquiring			= "Acquiring",
.altitude				= "Alt",
.calibration            = "Calibration",
.daytime_theme_day			= "Day theme", // MaxLen: 16
.daytime_theme_night			= "Night theme", // MaxLen: 16
.volume					= "Volume", // MaxLen: 8
.roaming				= "Roaming", // MaxLen 16 (with ':' + .on or .off)
.aprs_channel				= "Channel", // MaxLen 16 (with ':' + .location)
.auto_lock				= "Auto Lock", // MaxLen 16 (with ':' + .off or 0.5..15 (.5 step) + 'min')
.trackball				= "Trackball", // MaxLen 16 (with ':' + .on or .off)
.tx_inhibit				= "TX Inhibit", // MaxLen 16 (with ':' + .on or .off)
.mute					= "Mute", // MaxLen: 16 (with ':' + .on or .off)
};
/********************************************************************
 *
 * VERY IMPORTANT.
 * This file should not be saved with UTF-8 encoding
 * Use Notepad++ on Windows with ANSI encoding
 * or emacs on Linux with windows-1252-unix encoding
 *
 ********************************************************************/
#endif /* USER_INTERFACE_LANGUAGES_ENGLISH_H_ */
