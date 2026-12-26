#ifndef CLOCKSYNCGUARD_H
#define CLOCKSYNCGUARD_H

// Decides whether a Sync Clock attempt may actually apply its clock-adjust
// delta - see QUACK.md's "Clock sync" section. Pure/deterministic on
// purpose (no RTC, no network) so CommonTests can exercise the 12-hour
// boundary directly, since nothing can wait 12 real hours to test it
// end-to-end on hardware or in the emulator (both measure uptime at real
// wall-clock speed).
#define CLOCKSYNC_PROCEED 0
#define CLOCKSYNC_REJECT_TOOOLD 1
#define CLOCKSYNC_REJECT_ALREADYSYNCED 2

unsigned char DecideClockSyncAction(
    unsigned long currentUptimeSeconds,
    unsigned long lastDesiredStateIdChangedAtUptimeSeconds,
    unsigned char hasSeenAnyDesiredState,
    unsigned long maxDataAgeSeconds,
    const unsigned char* parsedDesiredStateId,
    const unsigned char* lastSyncedDesiredStateId);

#endif
