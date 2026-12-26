#include <string.h>
#include "ClockSyncGuard.h"

unsigned char DecideClockSyncAction(
    unsigned long currentUptimeSeconds,
    unsigned long lastDesiredStateIdChangedAtUptimeSeconds,
    unsigned char hasSeenAnyDesiredState,
    unsigned long maxDataAgeSeconds,
    const unsigned char* parsedDesiredStateId,
    const unsigned char* lastSyncedDesiredStateId)
{
    // Uptime, not the (possibly very wrong) RTC - judging "is my data too
    // old" using the clock this feature exists to fix would be
    // self-referential. Uptime is monotonic and untouched by pSetRtc.
    if (!hasSeenAnyDesiredState
        || (currentUptimeSeconds - lastDesiredStateIdChangedAtUptimeSeconds) > maxDataAgeSeconds)
    {
        return CLOCKSYNC_REJECT_TOOOLD;
    }

    // Same id as the last successful sync - the delta it carries has
    // already been applied once; applying it again would double-correct.
    if (strcmp((const char*)parsedDesiredStateId, (const char*)lastSyncedDesiredStateId) == 0)
    {
        return CLOCKSYNC_REJECT_ALREADYSYNCED;
    }

    return CLOCKSYNC_PROCEED;
}
