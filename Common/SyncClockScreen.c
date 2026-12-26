#include <stdio.h>
#include <string.h>
#include "SyncClockScreen.h"
#include "DisplayLayout.h"

// Row 7 is reserved for the Page Up/Page Down/Return menu, same as every
// other screen's last row.
#define SYNCCLOCK_VISIBLE_ROWS (DISPLAY_ROWS - 1)

// Deliberately not DiagnosticScreen.c's generic line-count-plus-BuildLine
// shape reused wholesale - the content here is small and fixed, so a shared
// abstraction between the two would be more machinery than either needs.
#define SYNCCLOCK_LINE_COUNT 5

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

static void BuildLine(char* out, int lineIndex, const SyncClockStatus* status)
{
    char timeBuffer[9];

    out[0] = 0;

    switch (lineIndex)
    {
        case 0:
            snprintf(out, DISPLAY_COLS + 1, "Sync Clock");
            break;

        case 1:
            switch (status->state)
            {
                case CLOCKSYNC_WAITING:
                    snprintf(out, DISPLAY_COLS + 1, "Waiting: %ds", status->secondsRemaining);
                    break;
                case CLOCKSYNC_SYNCED:
                    snprintf(out, DISPLAY_COLS + 1, "Synced OK");
                    break;
                case CLOCKSYNC_TIMEDOUT:
                    snprintf(out, DISPLAY_COLS + 1, "No response");
                    break;
                case CLOCKSYNC_REJECTED:
                    snprintf(out, DISPLAY_COLS + 1, "Not synced");
                    break;
            }
            break;

        case 2:
            if (status->state == CLOCKSYNC_SYNCED)
            {
                snprintf(out, DISPLAY_COLS + 1, "Delta: %+lds", status->appliedDeltaSeconds);
            }
            else if (status->state == CLOCKSYNC_TIMEDOUT)
            {
                snprintf(out, DISPLAY_COLS + 1, "Timed out - try again");
            }
            else if (status->state == CLOCKSYNC_REJECTED)
            {
                if (status->rejectReason == CLOCKSYNC_REJECT_TOOOLD)
                {
                    snprintf(out, DISPLAY_COLS + 1, "No data in 12h");
                }
                else
                {
                    snprintf(out, DISPLAY_COLS + 1, "Already synced");
                }
            }
            break;

        case 3:
            if (status->state == CLOCKSYNC_SYNCED)
            {
                FormatTime(timeBuffer, (DateTimeStruct*)&status->before, 1);
                snprintf(out, DISPLAY_COLS + 1, "Was: %s", timeBuffer);
            }
            break;

        case 4:
            if (status->state == CLOCKSYNC_SYNCED)
            {
                FormatTime(timeBuffer, (DateTimeStruct*)&status->after, 1);
                snprintf(out, DISPLAY_COLS + 1, "Now: %s", timeBuffer);
            }
            break;

        default:
            break;
    }
}

void SyncClockScreen_Render(unsigned char* buffer, const SyncClockStatus* status)
{
    int row;

    for (row = 0; row < SYNCCLOCK_VISIBLE_ROWS; ++row)
    {
        int lineIndex = currentPage * SYNCCLOCK_VISIBLE_ROWS + row;
        char lineText[DISPLAY_COLS + 1];

        if (lineIndex < SYNCCLOCK_LINE_COUNT)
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

void SyncClockScreen_PageUp()
{
    if (currentPage > 0)
    {
        --currentPage;
    }
}

void SyncClockScreen_PageDown()
{
    int maxPage = (SYNCCLOCK_LINE_COUNT - 1) / SYNCCLOCK_VISIBLE_ROWS;
    if (currentPage < maxPage)
    {
        ++currentPage;
    }
}

void SyncClockScreen_Reset()
{
    currentPage = 0;
}
