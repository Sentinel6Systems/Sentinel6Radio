/*
 * S6 1.3.43: PTT from USB, for the battery test. It is an option that the CPS switches on and off, under a
 * debugging menu.
 *
 * In every build, refused unless the radio's setting BIT_USB_PTT_ALLOWED is set ('C' 0xC2, from the CPS's debugging
 * menu; off by default). 'C' 0xC1 1 holds PTT, 'C' 0xC1 0 lets it go. Held PTT is the same BUTTON_PTT bit the side PTT
 * gives (buttonsCheckButtonsEvent), so the TOT, the power, RX Only, the keyed-channel refusal, Busy Lock, the TX screen
 * and the key icons all apply. The firmware drops it:
 * - when no "1" came for S6_USB_PTT_KEEPALIVE_MS (the host stopped),
 * - S6_USB_PTT_MAX_MS after the first "1" (a hard limit),
 * - when the USB link goes quiet (the cable is pulled),
 * - when the setting is turned off.
 * After a limit (the first three) it stays dropped until a "0": a "1" is refused with S6_USB_PTT_DROPPED.
 *
 * No hardware here: host-tested.
 */
#ifndef _S6_USB_PTT_H_
#define _S6_USB_PTT_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_USB_PTT_KEEPALIVE_MS  5000U
#define S6_USB_PTT_MAX_MS        90000U

enum
{
	S6_USB_PTT_DONE = 0,
	S6_USB_PTT_NOT_ALLOWED = 1,   // the setting is off (or the radio is locked after Wipe Radio)
	S6_USB_PTT_DROPPED = 2        // a limit dropped it: send 0, then 1 again
};

typedef struct
{
	bool holding;
	bool dropped;
	uint32_t firstOnAt;
	uint32_t lastOnAt;
} s6UsbPtt_t;

void s6UsbPttInit(s6UsbPtt_t *s);
// A 'C' 0xC1 request: on = 1 hold, 0 let go. Returns S6_USB_PTT_DONE, _NOT_ALLOWED or _DROPPED.
uint8_t s6UsbPttCommand(s6UsbPtt_t *s, uint32_t nowMs, bool on, bool allowed);
// Is PTT held now? Applies the limits (and may drop it).
bool s6UsbPttHeld(s6UsbPtt_t *s, uint32_t nowMs, bool allowed, bool hostActive);

#endif
