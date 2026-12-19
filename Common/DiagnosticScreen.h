#ifndef DIAGNOSTICSCREEN_H
#define DIAGNOSTICSCREEN_H

#include "HeatingStatus.h"

// Renders the current page into buffer, except for the last row, which the
// caller docks the Page Up/Page Down/Return menu onto separately via
// DisplayMenuOnHardware() (same mechanism every other screen uses).
void DiagnosticScreen_Render(unsigned char* buffer, const HeatingStatus* status);

// Moves to the previous/next page, clamped - a no-op past either end.
void DiagnosticScreen_PageUp();
void DiagnosticScreen_PageDown();

// Call on entering the screen, so it always opens at the first page.
void DiagnosticScreen_Reset();

#endif
