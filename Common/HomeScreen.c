#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string.h>
#include "HomeScreen.h"
#include "DisplayLayout.h"

const char* ZoneMnemonics[DISPLAYED_ZONE_COUNT] = { "LVNG", "KDDS", "MSTR", "STDY" };

// Pads/truncates text to exactly DISPLAY_COLS and writes it into the given
// row of buffer.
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

// Lays left flush at column 0 and right flush at the row's far edge, with
// the gap between them left as blank space.
static void WritePaired(unsigned char* buffer, int row, const char* left, const char* right)
{
    char rowText[DISPLAY_COLS + 1];
    int leftLen = (int)strlen(left);
    int rightLen = (int)strlen(right);

    memset(rowText, ' ', DISPLAY_COLS);
    rowText[DISPLAY_COLS] = 0;
    memcpy(rowText, left, leftLen);
    memcpy(rowText + (DISPLAY_COLS - rightLen), right, rightLen);

    WriteRow(buffer, row, rowText);
}

// Reformats the raw reading into a fixed 5-char field: " 4.3C"/"44.3C"/
// "-4.3C", or "  ERR" when invalid, or when a 3-digit integer part or a
// 2-digit negative would overflow the field once the "C" suffix is added.
static void FormatHomeTemperature(char* out, float value, unsigned char valid)
{
    char raw[16];

    if (!valid)
    {
        strcpy(out, "  ERR");
        return;
    }

    snprintf(raw, sizeof(raw), "%.1f", value);
    if (strlen(raw) > 4)
    {
        strcpy(out, "  ERR");
        return;
    }

    snprintf(out, 6, "%4sC", raw);
}

void HomeScreen_Render(unsigned char* buffer, const HeatingStatus* status)
{
    char row0[DISPLAY_COLS + 1];
    char dateStr[6];
    char timeStr[6];
    char tempStr[6];
    char zoneText[DISPLAYED_ZONE_COUNT][10];
    char hwText[10];
    int i;

    // Row 0: date left, time centered, temperature right-aligned.
    snprintf(dateStr, sizeof(dateStr), "%02d/%02d", status->currentDateTime.day, status->currentDateTime.month);
    snprintf(timeStr, sizeof(timeStr), "%02d:%02d", status->currentDateTime.hours, status->currentDateTime.minutes);
    FormatHomeTemperature(tempStr, status->temperatureValue, status->temperatureValid);

    memset(row0, ' ', DISPLAY_COLS);
    row0[DISPLAY_COLS] = 0;
    memcpy(row0, dateStr, strlen(dateStr));
    memcpy(row0 + (DISPLAY_COLS - 5) / 2, timeStr, strlen(timeStr));
    memcpy(row0 + (DISPLAY_COLS - 5), tempStr, 5);
    WriteRow(buffer, 0, row0);

    // Row 1: blank spacer.
    WriteRow(buffer, 1, "");

    // Row 2: hot water left (bracket padded to match the 4-letter zone
    // mnemonics' width so every row's brackets line up in the same column),
    // BOOST right-aligned, blank unless any zone is currently boosted.
    snprintf(hwText, sizeof(hwText), "HW  [%3s]", status->hotWaterNeeded ? "ON" : "OFF");
    WritePaired(buffer, 2, hwText, status->boostActive ? "BOOST" : "");

    // Rows 3-4: the four zone mnemonics, two per row, right-hand one
    // right-aligned to the row's edge.
    for (i = 0; i < DISPLAYED_ZONE_COUNT; ++i)
    {
        snprintf(zoneText[i], sizeof(zoneText[i]), "%s[%3s]", ZoneMnemonics[i], status->zoneActive[i] ? "ON" : "OFF");
    }
    WritePaired(buffer, 3, zoneText[0], zoneText[1]);
    WritePaired(buffer, 4, zoneText[2], zoneText[3]);

    // Row 5: blank spacer, giving the menu row below it some clearance.
    WriteRow(buffer, 5, "");

    // Row 6 (the menu row) is left untouched - the caller docks the menu
    // onto it separately via DisplayMenuOnHardware().
}
