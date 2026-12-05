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
bool ParseDesiredStateBlock(
	const unsigned char* desiredStateBlock,
	const unsigned char* myBootId,
	const unsigned char* lastDesiredStateId,
	unsigned char* parsedDesiredStateId,
	int parsedDesiredStateIdMaxLength,
	unsigned char* parsedDesiredState,
	int parsedDesiredStateMaxLength,
	long* parsedZoneBoostDurationsMs);

#endif