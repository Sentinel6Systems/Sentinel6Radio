/*
 * S6 1.3.22: what the home screen shows for its channel while the zone scan's receiver is on another
 * channel (the 2 s knob display during a call, the selected channel while the scan looks). The encryption state and
 * the power come from the shown channel's record, not from the receiver. The key rule is the one the radio already
 * uses to transmit and receive (hrc6000ResolveAesTxKeyId), moved here so both use the same code.
 */
#ifndef _S6_SHOWN_H_
#define _S6_SHOWN_H_

#include <stdbool.h>
#include <stdint.h>

// The key slot a channel transmits with: 0 clear. S6 1.3.25: chEncrypt 1..12 is Key 1..12, every other
// value (0, 13..254, 0xFF) is clear; there is no radio-wide TX key any more. A record with the Optional DMR ID flag
// still set is clear (the loader has already turned such a channel's byte 42 into chEncrypt and cleared the flag).
#define S6_CHANNEL_KEYS 12
uint8_t s6ChannelKeyId(bool optionalDmrIdFlag, uint8_t chEncrypt);
// S6 1.3.54: a key byte that is neither a key (1-12) nor Off (0, or 0xFF as the CPS writes it):
// a damaged or foreign codeplug. A digital channel with it refuses PTT with "No Key" (fail closed), never clear.
bool s6ChannelKeyByteBad(bool optionalDmrIdFlag, uint8_t chEncrypt);

// The key byte that a damaged channel or VFO record gets
// when it is read: PTT is refused with "No Key", and every call on it is silent.
#define S6_KEY_BYTE_DAMAGED   0xFEU
// The key byte of a record whose old own-ID flag is set, from byte 42: 0xA1-0xAC = Key 1-12, 0xAF = clear, else damaged
uint8_t s6ChannelKeyFromOwnIdMark(uint8_t mark);
// The key byte after the check of the stored Channel Type (byte 24: 0 Analog, 1 Digital, 2 SPDR, else damaged)
uint8_t s6ChannelKeyForType(uint8_t storedType, uint8_t chEncrypt);
// The channel names a key (Key 1..12, loaded or not, or a byte that is neither a key nor Off, which shows "No
// Key"): only calls decrypted with that key are heard there
bool s6ChannelNamesKey(bool optionalDmrIdFlag, uint8_t chEncrypt);

// S6 1.5.1: PTT is refused with "No Key". channelDigital: the channel's record; radioDigital: the mode the radio is in.
// A Digital channel that names a key sends in DMR mode with that key.
bool s6TxKeyRefused(bool channelDigital, bool radioDigital, bool namesKey, bool keyMissing);

// 0 clear, 1 encrypted, 2 its key is not in the radio (red "KEY?"): an FM channel is 0. 1.3.41: 0 and 1 both show blue "DMR"
uint8_t s6ChannelEncState(bool digital, uint8_t keyId, bool keyLoaded);

// S6 1.3.23: every channel has its own power, the record's byte 25 (libreDMR_Power): 1..9 the radio's
// nine power steps (50 mW .. the top power). 0 (was "From Radio") and over 9 read as 9, the top power. The radio-wide
// power (settings byte 70) is no longer read.
// S6 1.3.34: five named levels, the same bytes on
// both radio types: V-LO 50 mW = 1, LO 500 mW = 3, MED 2 W = 6, HI 5 W = 8, V-HI 10 W = 9 (10 W radios only). Any
// other byte reads as the top level: HI on a 5 W radio, V-HI on a 10 W radio. Each level drives the transmitter with
// its step of trxUpdate_PA_DAC_Drive (0..8): V-LO 0, LO 2, MED 5; HI 8 on 5 W (the calibrated high point), 7 on
// 10 W (the calibrated mid point, 5 W); V-HI 8 (the calibrated high point).
#define S6_POWER_STEPS 9
#if defined(PLATFORM_VARIANT_UV380_PLUS_10W)
#define S6_POWER_NAMED 5
#else
#define S6_POWER_NAMED 4
#endif
uint8_t s6ChannelPowerByte(uint8_t librePower);            // the level's byte: 1, 3, 6, 8 (and 9 on 10 W); else the top
uint8_t s6ChannelPowerLevel(uint8_t librePower);           // the transmitter's step 0..8 of that level
uint8_t s6ChannelPowerStep(uint8_t librePower, bool up);   // one level up or down (stays at the ends)
const char *s6PowerName(uint8_t level);                    // the name of a step: "V-LO", "LO", "MED", "HI", "V-HI"

// The home screen's choice: the receiver's state when the screen shows the tuned channel, else the record's
uint8_t s6ShownEncState(bool showsOtherChannel, uint8_t receiverState, uint8_t channelState);

// S6 1.3.22: the key the receive side uses. While the zone scan's screen code runs with another channel's record
// in currentChannelData, the tuned channel's key is held (heldKeyId >= 0) and used instead of the current one.
uint8_t s6RxKeyId(int16_t heldKeyId, uint8_t currentKeyId);

// S6 1.3.31: "The mode badge stays associated with whatever channel card is DISPLAYED." While
// the zone scan's receiver is on another channel, the displayed channel's record and context are in place only inside a
// window (the channel screen's code). Every drawing of the top bar or the card must happen inside it. A drawing that
// starts outside the window (the main loop's top bar redraw: battery, clock, FM squelch) opens it first and closes it
// after; one that starts inside leaves it open (closing it there put the tuned channel's data back under the screen).
bool s6ShownEnterSwaps(bool away, bool inWindow);   // the window opens now: the displayed channel's data go in
bool s6ShownLeaveSwaps(bool away, bool inWindow);   // the window closes now: the tuned channel's data go back
bool s6ShownDrawOpensWindow(bool inWindow);         // a drawing opens (and afterwards closes) the window itself

// S6 1.3.31: the signal bar and the receive arrow belong to the displayed channel. While the receiver is on another
// channel (looking, or a short peek), nothing is shown as received: the bar is drawn empty.
#define S6_SHOWN_NO_SIGNAL_DBM (-200)
int16_t s6ShownSignalDbm(bool receiverAway, int16_t receiverDbm);

// S6 1.3.34: the mode badge after the antenna. On an SPDR channel always
// "SPDR" (violet), idle and while sending, whatever the DMR encryption state says. Otherwise as
// before: "KEY?" (the key is not in the radio), "ENC", "DMR", "FM".
// S6 1.3.41: the badge shows the mode
// only. An encrypted DMR channel shows the blue "DMR" badge; the amber "ENC" badge is gone everywhere. "KEY?" (red, the
// key is not in the radio) stays until the roadmap's key icons replace it (not decided).
// S6 1.3.42: KEY? goes too: the badge is FM, DMR or SPDR; the key icons tell the encryption (s6KeyIcon)
// S6 1.5.2 (spec 2.2, 8b.1): "SPDR+" for SPDR at 3200, violet too (s6SpdrBadge)
typedef enum { S6_BADGE_FM = 0, S6_BADGE_DMR, S6_BADGE_SPDR, S6_BADGE_SPDR_PLUS } s6Badge_t;
s6Badge_t s6ModeBadge(bool isDigital, bool isSpdr, uint8_t encState);
s6Badge_t s6SpdrBadge(s6Badge_t badge, bool channelBoth, bool callHeard, bool callBoth); // the channel's rate; while a call is heard, the call's
const char *s6ModeBadgeText(s6Badge_t badge);

// S6 1.3.42: "The whole point behind the key icon is to clearly tell the user when their
// transmitting or receiving CONFIRMED, not assumed, or suggested, but confirmed encrypted or in the clear." On the
// channel card and the CALL card, in every mode. Idle, no traffic: none. Receiving: the key only for a call that is
// encrypted AND being decrypted (DMR: the receiver decrypts it; SPDR: it plays, after its key check), else the
// crossed-out key (FM, DMR clear, an encrypted call without its key, a refused or not yet confirmed SPDR reception).
// Transmitting: the key only when this transmission is really encrypted (DMR AES engaged, or SPDR), the crossed-out
// key when it goes out clear (FM, DMR clear); nothing in the moment before a digital transmission is set up.
typedef enum { S6_KEY_ICON_NONE = 0, S6_KEY_ICON_KEY, S6_KEY_ICON_CROSSED } s6KeyIcon_t;
// txState: 0 not transmitting or not yet set up, 1 on the air in clear, 2 on the air encrypted
s6KeyIcon_t s6KeyIcon(uint8_t txState, bool rxTraffic, bool rxConfirmedEncrypted);

// S6 1.3.42:
// what a key-up may do. A digital channel with a key (DMR Enc or SPDR) transmits only encrypted: its key must be in
// the radio and the radio must not relay a hotspot (which cannot encrypt). Never a clear fallback.
typedef enum { S6_TX_GATE_CLEAR = 0, S6_TX_GATE_ENCRYPTED, S6_TX_GATE_REFUSE } s6TxGate_t;
s6TxGate_t s6TxGate(bool digital, uint8_t keyId, bool keyLoaded, bool hotspot);
// The last check, where the DMR chip is set up for the call (HR-C6000.c, DMR_STATE_TX_START_1): a keyed channel
// whose encryption did not engage sends nothing (true: go on)
bool s6TxArmedOk(bool keyed, bool spdrChannel, bool aesActive, bool spdrActive);

#endif
