#include <stdio.h>
#include <string.h>
#include "DiagnosticScreen.h"
#include "DisplayLayout.h"
#include "OutputPins.h"

// Row 7 is reserved for the Page Up/Page Down/Return menu, same as every
// other screen's last row.
#define DIAGNOSTIC_VISIBLE_ROWS (DISPLAY_ROWS - 1)

// Flat, ordered, and deliberately not tied to any particular grouping -
// more lines can be added or reordered here without anything else in this
// file changing; the paging below is just "however many lines there are,
// divided into pages of DIAGNOSTIC_VISIBLE_ROWS".
#define DIAGNOSTIC_LINE_COUNT 20

static int currentPage = 0;

static void WriteRow(unsigned char* buffer, int row, const char* text)
{
    unsigned char* dest = buffer + (row * DISPLAY_COLS);
    int len = (int)strlen(text);
    if (len > DISPLAY_COLS)
    {
        len = DISPLAY_COLS;
    }
    memcpy(dest, text, len);
    memset(dest + len, ' ', DISPLAY_COLS - len);
}

// DDD:HH:MM.SS - fixed width regardless of magnitude (days clamped to 999,
// the largest that still fits the 3-digit field).
static void FormatDuration(char* out, unsigned long totalSeconds)
{
    unsigned long days = totalSeconds / 86400;
    unsigned long remainder = totalSeconds % 86400;
    unsigned long hours = remainder / 3600;
    unsigned long minutes = (remainder % 3600) / 60;
    unsigned long seconds = remainder % 60;

    if (days > 999)
    {
        days = 999;
    }

    snprintf(out, 13, "%03lu:%02lu:%02lu.%02lu", days, hours, minutes, seconds);
}

static const unsigned char OutputBits[6] = {
    OUTPUT_ACTUATOR1, OUTPUT_ACTUATOR2, OUTPUT_ACTUATOR3,
    OUTPUT_ACTUATOR4, OUTPUT_ACTUATOR5, OUTPUT_ACTUATOR6
};

static void BuildLine(char* out, int lineIndex, const HeatingStatus* status)
{
    char duration[13];

    switch (lineIndex)
    {
        case 0:
            snprintf(out, DISPLAY_COLS + 1, "V:%s", status->version);
            break;

        case 1:
            snprintf(out, DISPLAY_COLS + 1, "T:%s", status->temperatureText);
            break;

        case 2:
            snprintf(out, DISPLAY_COLS + 1, "WF:%s", status->wifiConnected ? "UP" : "DOWN");
            break;

        case 3:
            FormatDuration(duration, status->uptimeSeconds);
            snprintf(out, DISPLAY_COLS + 1, "UP:%s", duration);
            break;

        case 4:
            // "Last seen" - time since a packet last actually arrived from
            // the bridge, not how long the connection itself has been up.
            FormatDuration(duration, status->secondsSinceLastContact);
            snprintf(out, DISPLAY_COLS + 1, "LSTS:%s", duration);
            break;

        case 5:
        {
            // Show as much of the boot id as the row has room for, not an
            // arbitrarily short slice of it.
            const int labelWidth = 6; // "BOOT:."
            int avail = DISPLAY_COLS - labelWidth;
            int len = (int)strlen(status->bootId);
            const char* tail = len > avail ? status->bootId + (len - avail) : status->bootId;
            snprintf(out, DISPLAY_COLS + 1, "BOOT:.%s", tail);
            break;
        }

        case 6:
        {
            // Right-aligned, using as much of the remaining width as it has.
            const int labelWidth = 3; // "DS:"
            int avail = DISPLAY_COLS - labelWidth;
            int len = (int)strlen(status->desiredStateId);
            const char* tail = len > avail ? status->desiredStateId + (len - avail) : status->desiredStateId;
            int tailLen = (int)strlen(tail);

            memset(out, ' ', DISPLAY_COLS);
            out[DISPLAY_COLS] = 0;
            out[0] = 'D';
            out[1] = 'S';
            out[2] = ':';
            memcpy(out + (DISPLAY_COLS - tailLen), tail, tailLen);
            break;
        }

        case 7:
            snprintf(out, DISPLAY_COLS + 1, "Hot Water: %s", status->hotWaterNeeded ? "on" : "off");
            break;

        case 8:
            snprintf(out, DISPLAY_COLS + 1, "Boiler: %s", (status->outputState & OUTPUT_BOILER) ? "on" : "off");
            break;

        case 9: case 10: case 11: case 12: case 13:
        {
            int zoneIndex = lineIndex - 9;
            snprintf(out, DISPLAY_COLS + 1, "Zone %d: %s", zoneIndex + 1, status->zoneActive[zoneIndex] ? "on" : "off");
            break;
        }

        case 14: case 15: case 16: case 17: case 18: case 19:
        {
            int outputIndex = lineIndex - 14;
            snprintf(out, DISPLAY_COLS + 1, "Output %d: %s", outputIndex + 1, (status->outputState & OutputBits[outputIndex]) ? "on" : "off");
            break;
        }

        default:
            out[0] = 0;
            break;
    }
}

void DiagnosticScreen_Render(unsigned char* buffer, const HeatingStatus* status)
{
    int row;

    for (row = 0; row < DIAGNOSTIC_VISIBLE_ROWS; ++row)
    {
        int lineIndex = currentPage * DIAGNOSTIC_VISIBLE_ROWS + row;
        char lineText[DISPLAY_COLS + 1];

        if (lineIndex < DIAGNOSTIC_LINE_COUNT)
        {
            BuildLine(lineText, lineIndex, status);
        }
        else
        {
            lineText[0] = 0;
        }

        WriteRow(buffer, row, lineText);
    }
}

void DiagnosticScreen_PageUp()
{
    if (currentPage > 0)
    {
        --currentPage;
    }
}

void DiagnosticScreen_PageDown()
{
    int maxPage = (DIAGNOSTIC_LINE_COUNT - 1) / DIAGNOSTIC_VISIBLE_ROWS;
    if (currentPage < maxPage)
    {
        ++currentPage;
    }
}

void DiagnosticScreen_Reset()
{
    currentPage = 0;
}
