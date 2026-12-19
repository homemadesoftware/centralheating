#ifndef DISPLAYLAYOUT_H
#define DISPLAYLAYOUT_H

// The e-paper panel, used rotated 90 degrees, is a 250x122px landscape
// canvas. At Font16 (11x16px cells) that's floor(250/11)=22 columns by
// floor(122/16)=7 rows.
#define DISPLAY_ROWS 7
#define DISPLAY_COLS 22
#define DISPLAY_BUFFER_SIZE (DISPLAY_ROWS * DISPLAY_COLS)

// Zones 1-4 only - zone 5 has no room assigned yet, so it never appears on
// the home screen (it's still shown, as "Zone 5", on the Diagnostics screen).
#define DISPLAYED_ZONE_COUNT 4
extern const char* ZoneMnemonics[DISPLAYED_ZONE_COUNT];

#endif
