// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// The build profile's name as text in the image, so a tool that has only the image file can read it. The text is there
// once. Nothing in the code reads it: the link keeps it by name (Makefile). The compile fails when the profile and the
// debug switches do not agree
#ifdef S6_PROFILE
#define S6_BENCH_TOOLS	(CONFIG_DEBUGLINK || CONFIG_DEBUG_MEM || CONFIG_STUB_ENTRY || CONFIG_TASK_STACKS || CONFIG_CPS_FAST || \
			 CONFIG_DIAG || CONFIG_CRASH_LOG || CONFIG_CRASH_SCREEN || CONFIG_FAULT_TRACE || CONFIG_VOICE_CAPTURE || \
			 CONFIG_S6_TWO_SLOT)
#if S6_PROFILE_RELEASE && S6_BENCH_TOOLS
#error "the release profile with a bench tool switched on"
#endif

const char s6_profile_mark[] = "S6-PROFILE=" S6_PROFILE ";";
#endif
