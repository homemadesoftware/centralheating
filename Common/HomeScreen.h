#ifndef HOMESCREEN_H
#define HOMESCREEN_H

#include "HeatingStatus.h"

// Renders the full DISPLAY_ROWS x DISPLAY_COLS home screen into buffer,
// except for the last row, which the caller docks the menu onto separately
// via DisplayMenuOnHardware() (same mechanism every other screen uses).
void HomeScreen_Render(unsigned char* buffer, const HeatingStatus* status);

#endif
