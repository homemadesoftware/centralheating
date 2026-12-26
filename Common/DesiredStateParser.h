#ifndef DESIREDSTATEPARSER_H
#define DESIREDSTATEPARSER_H

#include <stdbool.h>

#define DESIRED_STATE_ZONE_COUNT 5

// parsedZoneBoostDurationsMs must point to an array of DESIRED_STATE_ZONE_COUNT
// longs - zone-boost-1..5 are a duration in milliseconds to boost the zone
// for once this block is applied, not an absolute until-timestamp (see
// QUACK.md's "Zone boost" section for why - comparing a UTC timestamp minted
// elsewhere against this device's hand-set RTC isn't safe across a BST
// transition). 0 means "not boosted" for a zone.
//
// parsedHotWaterDurationMs is the same idea for hot water (wire key "hwd") -
// only meaningful when parsedDesiredState comes back "on". 0 (or the key
// being absent entirely) means "no duration specified" - the caller decides
// what default that falls back to, this just reports what was actually on
// the wire.
//
// parsedClockAdjustSeconds (wire key "ca") is how many seconds the Pico's
// own clock is believed to be off by - see QUACK.md's "Clock sync" section.
// Unlike every other out-param here, this is reported regardless of the
// overall boot-id/id gating below (the return value) - "Sync Clock" is a
// local, physical, one-off action, not something applied automatically on
// every new block, so it reads whatever was most recently on the wire
// rather than only when this function says there's something new to act on.
bool ParseDesiredStateBlock(
	const unsigned char* desiredStateBlock,
	const unsigned char* myBootId,
	const unsigned char* lastDesiredStateId,
	unsigned char* parsedDesiredStateId,
	int parsedDesiredStateIdMaxLength,
	unsigned char* parsedDesiredState,
	int parsedDesiredStateMaxLength,
	long* parsedZoneBoostDurationsMs,
	long* parsedHotWaterDurationMs,
	long* parsedClockAdjustSeconds);

#endif