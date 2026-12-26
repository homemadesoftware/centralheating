#ifndef SYNCCLOCKSCREEN_H
#define SYNCCLOCKSCREEN_H

#include "HardwareAbstraction.h"
#include "DateTime.h"
#include "ClockSyncGuard.h"

// Mirrors QUACK.md's "Clock sync" states - CLOCKSYNC_IDLE is never actually
// rendered (the screen is only entered once the menu arms a wait), kept
// here so CentralHeating.c and this module agree on the same four values.
// No separate "timed out" state - once the 20s wait runs out,
// CLOCKSYNC_REJECTED with whatever reason was last decided covers it.
#define CLOCKSYNC_IDLE      0
#define CLOCKSYNC_WAITING   1
#define CLOCKSYNC_SYNCED    2
#define CLOCKSYNC_REJECTED  3

typedef struct tagSyncClockStatus
{
    unsigned char state;
    int secondsRemaining;
    long appliedDeltaSeconds;
    DateTimeStruct before;
    DateTimeStruct after;
    // Only meaningful when state == CLOCKSYNC_REJECTED - one of
    // ClockSyncGuard.h's CLOCKSYNC_REJECT_* values.
    unsigned char rejectReason;
} SyncClockStatus;

// Renders the current page into buffer, except for the last row, which the
// caller docks the Page Up/Page Down/Return menu onto separately via
// DisplayMenuOnHardware() - same mechanism DiagnosticScreen_Render uses.
void SyncClockScreen_Render(unsigned char* buffer, const SyncClockStatus* status);

// Moves to the previous/next page, clamped - a no-op past either end.
void SyncClockScreen_PageUp();
void SyncClockScreen_PageDown();

// Call on entering the screen, so it always opens at the first page.
void SyncClockScreen_Reset();

#endif
