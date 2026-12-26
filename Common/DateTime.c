#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "../Common/HardwareAbstraction.h"
#include "../Common/DateTime.h"


int IsLeapYear(int year)
{
    return ((!(year % 4) && (year % 100)) || !(year % 400));
}

int DaysInMonthForYear(int year, int month)
{
    static const int daysInMonth[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

    if (month == 2 && IsLeapYear(year))
    {
        return 29;
    }
    return daysInMonth[month - 1];
}

// Gets the number of days in a month for a given year
int GetNumDaysInMonth(DateTimeStruct* pdt)
{
    return DaysInMonthForYear(pdt->year + 2000, pdt->month);
}


void FormatTime(char *buffer, DateTimeStruct *pdt, unsigned char seconds)
{
    buffer[0] = (pdt->hours / 10) + '0';
    buffer[1] = (pdt->hours % 10) + '0';
    buffer[2] = ':';
    buffer[3] = (pdt->minutes / 10) + '0';
    buffer[4] = (pdt->minutes % 10) + '0';
    if (!seconds)
    {
        buffer[5] = 0;
        return;
    }
    buffer[5] = ':';
    buffer[6] = (pdt->seconds / 10) + '0';
    buffer[7] = (pdt->seconds % 10) + '0';
    buffer[8] = 0;
}


void FormatDate(char *buffer, DateTimeStruct *pdt)
{
    buffer[0] = (pdt->day / 10) + '0';
    buffer[1] = (pdt->day % 10) + '0';
    buffer[2] = '/';
    buffer[3] = (pdt->month / 10) + '0';
    buffer[4] = (pdt->month % 10) + '0';
    buffer[5] = '/';
    buffer[6] = (pdt->year / 10) + '0';
    buffer[7] = (pdt->year % 10) + '0';
    buffer[8] = 0;
}


void FormatIso8601DateTime(char *buffer, int size, DateTimeStruct *pdt)
{
    snprintf(buffer, size, "%04d-%02d-%02dT%02d:%02d:%02d",
        pdt->year + 2000, pdt->month, pdt->day,
        pdt->hours, pdt->minutes, pdt->seconds);
}


void AddSecondsToDateTime(DateTimeStruct* pdt, int seconds, DateTimeStruct* result)
{
    int secondsLeft, secondsAdded, secondsToNextMinute, numDays;
    int secondsSubtracted, secondsToPrevMinute;

    // First copy
    result->day = pdt->day;
    result->dayOfWeek = pdt->dayOfWeek;
    result->hours = pdt->hours;
    result->minutes = pdt->minutes;
    result->month = pdt->month;
    result->seconds = pdt->seconds;
    result->year = pdt->year;
    
    // now advance by seconds paying attention to rollovers
    secondsLeft = seconds;
    while (secondsLeft > 0)
    {
        secondsToNextMinute = 60 - result->seconds;
        secondsAdded = secondsLeft < secondsToNextMinute ? secondsLeft : secondsToNextMinute;
        result->seconds += secondsAdded;
        secondsLeft -= secondsAdded;

        // look for overflows
        if (result->seconds >= 60)
        {
            result->seconds = 0;
            result->minutes++;
            if (result->minutes >= 60)
            {
                result->minutes = 0;
                result->hours++;
                if (result->hours >= 24)
                {
                    result->hours = 0;
                    result->day++;
                    numDays = GetNumDaysInMonth(result);
                    if (result->day > numDays)
                    {
                        result->day = 1;
                        result->month++;
                        if (result->month >= 12)
                        {
                            result->month = 1;
                            result->year++;
                        }
                    }
                }
            }
        }
    }

    // ...and the mirror image for a negative delta - Sync Clock needs this
    // when the Pico is running ahead of real time (QUACK.md's "ca" can be
    // negative), which no caller needed before it existed. Done in plain
    // int locals, not the unsigned char fields directly - decrementing one
    // of those below 0 wraps around (0 - 1 == 255) before a "< 0" check
    // ever sees it.
    if (secondsLeft < 0)
    {
        int secs = result->seconds;
        int mins = result->minutes;
        int hrs = result->hours;
        int dy = result->day;
        int mon = result->month;
        int yr = result->year;

        while (secondsLeft < 0)
        {
            secondsToPrevMinute = secs + 1;
            secondsSubtracted = -secondsLeft < secondsToPrevMinute ? -secondsLeft : secondsToPrevMinute;
            secs -= secondsSubtracted;
            secondsLeft += secondsSubtracted;

            // look for underflows
            if (secs < 0)
            {
                secs = 59;
                mins--;
                if (mins < 0)
                {
                    mins = 59;
                    hrs--;
                    if (hrs < 0)
                    {
                        hrs = 23;
                        dy--;
                        if (dy < 1)
                        {
                            mon--;
                            if (mon < 1)
                            {
                                mon = 12;
                                yr--;
                            }
                            dy = DaysInMonthForYear(yr + 2000, mon);
                        }
                    }
                }
            }
        }

        result->seconds = (unsigned char)secs;
        result->minutes = (unsigned char)mins;
        result->hours = (unsigned char)hrs;
        result->day = (unsigned char)dy;
        result->month = (unsigned char)mon;
        result->year = (unsigned char)yr;
    }
}

// Days from a fixed epoch (2000-01-01) to the given date - a proper
// calendar day-count (full years, then full months within the final
// year, then the day-of-month), not a "same day" shortcut, so it stays
// correct across a month/year boundary too.
long DaysSinceEpoch(DateTimeStruct* pdt)
{
    int year = pdt->year + 2000;
    long days = 0;
    int y, m;

    for (y = 2000; y < year; ++y)
    {
        days += IsLeapYear(y) ? 366 : 365;
    }

    for (m = 1; m < pdt->month; ++m)
    {
        days += DaysInMonthForYear(year, m);
    }

    return days + (pdt->day - 1);
}

// Seconds from "from" to "to" - negative if "to" is before "from". There
// was previously no way to measure the *size* of a gap between two
// DateTimeStructs at all (CompareDateTime only returns a sign,
// AddSecondsToDateTime only adds forward) - needed for things like "how
// many seconds are left on this boost," which AddSecondsToDateTime
// cannot answer on its own.
long SecondsBetweenDateTimes(DateTimeStruct* from, DateTimeStruct* to)
{
    long fromTotal = DaysSinceEpoch(from) * 86400L + from->hours * 3600L + from->minutes * 60L + from->seconds;
    long toTotal = DaysSinceEpoch(to) * 86400L + to->hours * 3600L + to->minutes * 60L + to->seconds;

    return toTotal - fromTotal;
}

// Returns <0 if dt1<dt2, 0 if they are equal and >0 if dt1>dt2
int CompareDateTime(DateTimeStruct* dt1, DateTimeStruct* dt2)
{
    if (dt1->year == dt2->year)
    {
        if (dt1->month == dt2->month)
        {
            if (dt1->day == dt2->day)
            {
                if (dt1->hours == dt2->hours)
                {
                    if (dt1->minutes == dt2->minutes)
                    {
                        if (dt1->seconds == dt2->seconds)
                        {
                            return 0;
                        }
                        else
                        {
                            return dt1->seconds - dt2->seconds;
                        }
                    }
                    else
                    {
                        return dt1->minutes - dt2->minutes;
                    }
                }
                else
                {
                    return dt1->hours - dt2->hours;
                }
            }
            else
            {
                return dt1->day - dt2->day;
            }
        }
        else
        {
            return dt1->month - dt2->month;
        }
    }
    else
    {
        return dt1->year - dt2->year;
    }
    
}


