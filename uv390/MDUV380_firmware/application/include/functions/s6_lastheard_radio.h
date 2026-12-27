/*
 * S6 1.3.62: Last Heard on the radio (spec 6.8): the one list (functions/s6_lastheard.h), its flash ring, the hooks that
 * feed it, and the distance and bearing text shared by the CALL card strip and the Last Heard card.
 */
#ifndef _S6_LASTHEARD_RADIO_H_
#define _S6_LASTHEARD_RADIO_H_

#include <stdbool.h>
#include <stdint.h>
#include "functions/s6_lastheard.h"
#include "functions/s6_geo.h"

extern s6Lh_t s6LastHeard;

void s6LhRadioInit(void);                     // at power-on, after the Wipe check: reads the newest snapshot back
void s6LhRadioTick(void);                     // every main loop pass: the save (at most once a minute, idle only)
void s6LhRadioPowerOff(void);                 // at power-off: a save if one is due
void s6LhRadioClear(void);                    // Clear List: the list and its 64 KB erased
void s6LhRadioClockTrue(void);                // the clock was set from a GPS fix or by the CPS

// DMR: a voice call's caller decoded (uiUtilities.c lastHeardListUpdate); the name as the CALL card shows it
void s6LhRadioDmr(uint32_t id, bool privateCall, const char *contact, bool contactIsName, const char *talkerAlias);
// DMR GPS Info LC, or an SPDR position packet that passed its checks: a position with the call of id
void s6LhRadioPosition(uint32_t id, double latDeg, double lonDeg);
// SPDR: the caller of the call being played, after its key check
void s6LhRadioSpdr(uint32_t id, bool privateCall, const char *contact, bool contactIsName, const char *chan);
// S6 1.3.66, every main loop pass: an SPDR caller the receiver shows (functions/s6_spdr_rx.h) is recorded, with its
// position when one came. Replaces the 1.3.39 / 1.3.63 rule (M18, option a) that an SPDR caller
// and its position live on the CALL card only.
void s6LhRadioSpdrPoll(void);
// S6 1.5.1, every main loop pass and before the card is drawn: a channel change clears the SPDR caller's card. Only while
// currentChannelData is the receiver's channel (not while the scan's screen code shows another one).
void s6SpdrCardFollowsChannel(void);

// The distance text for a caller's position: "12.4 km  47°T NE", or "---  ---" and false if it is not known (the
// call brought no position, or this radio has no live fix). Own position = the live GPS fix only.
bool s6LhRadioStrip(bool callerHasPos, double callerLat, double callerLon, char out[S6_GEO_STRIP_SIZE]);

// The CALL card of a DMR call (id): the position that came with this call, from Last Heard. false: none came.
bool s6LhRadioCallPos(uint32_t id, double *latDeg, double *lonDeg);

// The name shown for a caller, as the CALL card's first line: a contact name whole, else the callsign (first word of
// a DMR ID database entry or talker alias), else the ID; at most S6_LH_NAME_LEN characters
void s6LhRadioNameFor(uint32_t id, const char *source, bool isName, char out[S6_LH_NAME_LEN + 1]);

#endif
