#ifndef STATUSBUILDER_H
#define STATUSBUILDER_H

#include <stdbool.h>

#define STATUS_ZONE_COUNT 5

// zoneBoostRemainingMs must point to an array of STATUS_ZONE_COUNT longs -
// milliseconds left on each zone's boost (0 = that zone isn't currently
// boosted), emitted as zb1..zb5. hotWaterBoostRemainingMs is the same idea
// for hot water, emitted as hwb. Both are ground truth read back from this
// device's own clock, not anything the hub/app has to guess at.
void BuildStatus(
	unsigned char* destination, int maxLength,
	unsigned char* bootId,
	unsigned long uptime,
	unsigned char* currentTime,
	unsigned int inputs,
	unsigned int outputs,
	bool hotWaterOn,
	unsigned char* version,
	unsigned char* temperature,
	unsigned char* lastFullfilledState,
	long* zoneBoostRemainingMs,
	long hotWaterBoostRemainingMs);

#endif