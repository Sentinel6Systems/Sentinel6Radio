/*
 * Sentinel6 1.5.2: whom a programmed channel calls. The channel's own Contact, as the CPS set it; nothing in the radio
 * chooses another group for it. One thing takes its place for a while: a private call accepted in the accept box. It is
 * answered on the channel it was accepted on, and it ends with Side Button 2 + Red, a channel or zone change, the VFO or a switch-off.
 *
 * The settings have one place (overrideTG) for the channels and the VFO. The VFO keeps the group chosen in it: it is put
 * aside while the channels are on the screen, and is back when the VFO is opened again. It is kept until the switch-off.
 * Pure logic, host-tested.
 */
#ifndef S6_CHANNEL_GROUP_H
#define S6_CHANNEL_GROUP_H

#include <stdint.h>
#include <stdbool.h>

#define S6_CG_PC_FLAG  0x03U    // = PC_CALL_FLAG (HR-C6000.h), checked in uiUtilities.c
#define S6_CG_TS_BITS  0x0130U  // the channels' bits of tsManualOverride: the slot, and "the contact's slot is not used"

typedef struct
{
	int      callOn;   // the channel an accepted private call is answered on; 0: none
	uint16_t tsBefore; // tsManualOverride before that call
	uint32_t vfoGroup; // the VFO's own overrideTG while the channels are on the screen
} s6ChannelGroup_t;

static inline bool s6CgIsPrivate(uint32_t group)
{
	return ((group >> 24) == S6_CG_PC_FLAG);
}

static inline bool s6CgCallIsOn(const s6ChannelGroup_t *g, int channel, uint32_t group)
{
	return ((channel > 0) && (g->callOn == channel) && s6CgIsPrivate(group));
}

// The private call ends: the channel's Contact and time slot again. Also for the copy of the settings that is saved.
static inline void s6CgEnd(int callOn, uint16_t tsBefore, uint32_t *group, uint16_t *ts)
{
	if (callOn != 0)
	{
		*ts = (uint16_t)((*ts & ~S6_CG_TS_BITS) | (tsBefore & S6_CG_TS_BITS));
	}
	*group = 0U;
}

// A private call is accepted on this channel; before its group and slot are set
static inline void s6CgCall(s6ChannelGroup_t *g, int channel, uint32_t group, uint16_t ts)
{
	if (s6CgCallIsOn(g, channel, group) == false) // a second caller: the slot before the first one stays the channel's
	{
		g->tsBefore = ts;
	}
	g->callOn = channel;
}

// Every time a channel is loaded: only a private call accepted on it stays. True: something was dropped.
static inline bool s6CgLoad(s6ChannelGroup_t *g, int channel, uint32_t *group, uint16_t *ts)
{
	if (s6CgCallIsOn(g, channel, *group) || ((g->callOn == 0) && (*group == 0U)))
	{
		return false;
	}

	if (g->callOn == 0)
	{
		*ts = (uint16_t)(*ts & ~S6_CG_TS_BITS); // a stored group, with the slot that was set with it
	}
	s6CgEnd(g->callOn, g->tsBefore, group, ts);
	g->callOn = 0;
	return true;
}

// From the VFO to the channels. accepted: a private call accepted in the VFO is on, it ends; before: the VFO's group before it.
// A private contact chosen in the VFO is the VFO's choice and stays
static inline void s6CgLeaveVfo(s6ChannelGroup_t *g, uint32_t *group, bool accepted, uint32_t before)
{
	g->vfoGroup = ((accepted && s6CgIsPrivate(*group)) ? before : *group); // a group taken over after the call is the VFO's choice
	*group = 0U;
}

// From the channels to the VFO
static inline void s6CgEnterVfo(s6ChannelGroup_t *g, uint32_t *group, uint16_t *ts)
{
	s6CgEnd(g->callOn, g->tsBefore, group, ts);
	g->callOn = 0;
	*group = g->vfoGroup;
}

#endif
