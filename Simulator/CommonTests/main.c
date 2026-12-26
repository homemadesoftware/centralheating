// Plain-C tests for Common/'s pure helper functions - no DLL export, no
// marshaling, just compiling the real Common/*.c sources directly (the
// same trick x86Emulated.vcxproj already uses) and calling into them
// in-process. Hand-written asserts rather than a framework: these are
// small, pure, scalar-in/scalar-out functions, and a framework would be
// more ceremony than the thing it's testing.
//
// Exit code is the number of failures (0 = all passed), so this can be
// wired into CI later without any extra plumbing.

#include <stdio.h>
#include <string.h>
#include "../../Common/HardwareAbstraction.h"
#include "../../Common/DateTime.h"
#include "../../Common/DesiredStateParser.h"
#include "../../Common/ClockSyncGuard.h"

static int g_failureCount = 0;

static void Expect(int condition, const char* description)
{
    if (condition)
    {
        printf("PASS: %s\n", description);
    }
    else
    {
        printf("FAIL: %s\n", description);
        ++g_failureCount;
    }
}

static void ExpectEqLong(long actual, long expected, const char* description)
{
    if (actual == expected)
    {
        printf("PASS: %s\n", description);
    }
    else
    {
        printf("FAIL: %s (expected %ld, got %ld)\n", description, expected, actual);
        ++g_failureCount;
    }
}

static void ExpectEqStr(const unsigned char* actual, const char* expected, const char* description)
{
    if (strcmp((const char*)actual, expected) == 0)
    {
        printf("PASS: %s\n", description);
    }
    else
    {
        printf("FAIL: %s (expected \"%s\", got \"%s\")\n", description, expected, actual);
        ++g_failureCount;
    }
}

static DateTimeStruct MakeDateTime(int year, int month, int day, int hours, int minutes, int seconds)
{
    DateTimeStruct dt;
    dt.year = (unsigned char)year;
    dt.month = (unsigned char)month;
    dt.day = (unsigned char)day;
    dt.hours = (unsigned char)hours;
    dt.minutes = (unsigned char)minutes;
    dt.seconds = (unsigned char)seconds;
    dt.dayOfWeek = 0;
    return dt;
}

static void TestSecondsBetweenDateTimes(void)
{
    DateTimeStruct sameDayFrom = MakeDateTime(26, 12, 26, 10, 0, 0);
    DateTimeStruct sameDayTo = MakeDateTime(26, 12, 26, 10, 30, 0);
    ExpectEqLong(SecondsBetweenDateTimes(&sameDayFrom, &sameDayTo), 1800, "30 minutes apart, same day");
    ExpectEqLong(SecondsBetweenDateTimes(&sameDayTo, &sameDayFrom), -1800, "reversed order is negative");

    DateTimeStruct midnightFrom = MakeDateTime(26, 12, 26, 23, 50, 0);
    DateTimeStruct midnightTo = MakeDateTime(26, 12, 27, 0, 10, 0);
    ExpectEqLong(SecondsBetweenDateTimes(&midnightFrom, &midnightTo), 1200, "crosses midnight into the next day");

    DateTimeStruct monthFrom = MakeDateTime(26, 1, 31, 23, 59, 0);
    DateTimeStruct monthTo = MakeDateTime(26, 2, 1, 0, 1, 0);
    ExpectEqLong(SecondsBetweenDateTimes(&monthFrom, &monthTo), 120, "crosses a month boundary");

    DateTimeStruct yearFrom = MakeDateTime(26, 12, 31, 23, 59, 30);
    DateTimeStruct yearTo = MakeDateTime(27, 1, 1, 0, 0, 30);
    ExpectEqLong(SecondsBetweenDateTimes(&yearFrom, &yearTo), 60, "crosses a year boundary");

    // 2028 is a leap year - Feb has 29 days, so Feb 28 -> Mar 1 is two days.
    DateTimeStruct leapFrom = MakeDateTime(28, 2, 28, 12, 0, 0);
    DateTimeStruct leapTo = MakeDateTime(28, 3, 1, 12, 0, 0);
    ExpectEqLong(SecondsBetweenDateTimes(&leapFrom, &leapTo), 2L * 86400L, "spans Feb 29 in a leap year");

    // 2027 is not a leap year - Feb has only 28 days, so the same Feb 28 ->
    // Mar 1 span is one day shorter than the leap-year case above.
    DateTimeStruct nonLeapFrom = MakeDateTime(27, 2, 28, 12, 0, 0);
    DateTimeStruct nonLeapTo = MakeDateTime(27, 3, 1, 12, 0, 0);
    ExpectEqLong(SecondsBetweenDateTimes(&nonLeapFrom, &nonLeapTo), 86400L, "Feb has only 28 days in a non-leap year");

    // 2000 is divisible by 400, so it's a leap year despite also being
    // divisible by 100 - the one case the simple "divisible by 4" rule
    // gets wrong.
    DateTimeStruct y2000From = MakeDateTime(0, 2, 28, 0, 0, 0);
    DateTimeStruct y2000To = MakeDateTime(0, 2, 29, 0, 0, 0);
    ExpectEqLong(SecondsBetweenDateTimes(&y2000From, &y2000To), 86400L, "2000 is a leap year (divisible by 400)");

    DateTimeStruct equalA = MakeDateTime(26, 12, 26, 10, 0, 0);
    DateTimeStruct equalB = MakeDateTime(26, 12, 26, 10, 0, 0);
    ExpectEqLong(SecondsBetweenDateTimes(&equalA, &equalB), 0, "identical datetimes are zero seconds apart");
}

static void TestAddSecondsToDateTime_RoundTripsThroughSecondsBetween(void)
{
    // This is the property the boost-remaining-time feature actually
    // depends on: zoneBoostUntil/provideHotwaterUntil are always computed
    // via AddSecondsToDateTime, then measured back via
    // SecondsBetweenDateTimes - if these two didn't agree, every
    // "remaining time" reading would be wrong even if each function were
    // individually "correct" in isolation.
    DateTimeStruct from = MakeDateTime(26, 12, 26, 23, 55, 0);
    DateTimeStruct to;
    AddSecondsToDateTime(&from, 1800, &to);
    ExpectEqLong(SecondsBetweenDateTimes(&from, &to), 1800, "AddSecondsToDateTime + SecondsBetweenDateTimes round-trip, crossing midnight");

    DateTimeStruct from2 = MakeDateTime(26, 2, 28, 12, 0, 0);
    DateTimeStruct to2;
    AddSecondsToDateTime(&from2, 2 * 86400, &to2);
    ExpectEqLong(SecondsBetweenDateTimes(&from2, &to2), 2L * 86400L, "round-trip crossing a leap-year Feb 29");

    // Sync Clock can hand AddSecondsToDateTime a negative delta (the Pico
    // running ahead of real time) - this used to be a silent no-op since
    // the function only ever had a forward loop.
    DateTimeStruct from3 = MakeDateTime(26, 12, 26, 0, 5, 0);
    DateTimeStruct to3;
    AddSecondsToDateTime(&from3, -5045, &to3);
    ExpectEqLong(SecondsBetweenDateTimes(&from3, &to3), -5045L, "AddSecondsToDateTime round-trips a negative delta, crossing midnight backwards");
}

static void TestGetNumDaysInMonth(void)
{
    DateTimeStruct feb2028 = MakeDateTime(28, 2, 1, 0, 0, 0);
    Expect(GetNumDaysInMonth(&feb2028) == 29, "Feb 2028 (leap) has 29 days");

    DateTimeStruct feb2027 = MakeDateTime(27, 2, 1, 0, 0, 0);
    Expect(GetNumDaysInMonth(&feb2027) == 28, "Feb 2027 (non-leap) has 28 days");

    DateTimeStruct dec = MakeDateTime(26, 12, 1, 0, 0, 0);
    Expect(GetNumDaysInMonth(&dec) == 31, "December has 31 days");
}

static void TestCompareDateTime(void)
{
    DateTimeStruct a = MakeDateTime(26, 12, 26, 10, 0, 0);
    DateTimeStruct b = MakeDateTime(26, 12, 26, 10, 0, 0);
    Expect(CompareDateTime(&a, &b) == 0, "equal datetimes compare equal");

    DateTimeStruct later = MakeDateTime(26, 12, 26, 10, 0, 1);
    Expect(CompareDateTime(&a, &later) < 0, "earlier compares less than later");
    Expect(CompareDateTime(&later, &a) > 0, "later compares greater than earlier");
}

static void TestParseDesiredStateBlock_HotWaterOnWithDuration(void)
{
    unsigned char parsedDesiredStateId[64];
    unsigned char parsedDesiredState[32];
    long parsedZoneBoostDurationsMs[DESIRED_STATE_ZONE_COUNT];
    long parsedHotWaterDurationMs;
    long parsedClockAdjustSeconds;

    const unsigned char* block = (const unsigned char*)
        "bi boot-id-test\nhw on\nhwd 900000\nid 0000000000000002\n";

    bool applicable = ParseDesiredStateBlock(
        block, (const unsigned char*)"boot-id-test", (const unsigned char*)"0000000000000001",
        parsedDesiredStateId, sizeof(parsedDesiredStateId),
        parsedDesiredState, sizeof(parsedDesiredState),
        parsedZoneBoostDurationsMs,
        &parsedHotWaterDurationMs,
        &parsedClockAdjustSeconds);

    Expect(applicable, "matching boot-id with a higher id is applicable");
    ExpectEqStr(parsedDesiredState, "on", "hw parsed as on");
    ExpectEqLong(parsedHotWaterDurationMs, 900000, "hwd parsed as 900000ms");
}

static void TestParseDesiredStateBlock_HotWaterDurationAbsentDefaultsToZero(void)
{
    unsigned char parsedDesiredStateId[64];
    unsigned char parsedDesiredState[32];
    long parsedZoneBoostDurationsMs[DESIRED_STATE_ZONE_COUNT];
    long parsedHotWaterDurationMs;
    long parsedClockAdjustSeconds;

    const unsigned char* block = (const unsigned char*)
        "bi boot-id-test\nhw on\nid 0000000000000002\n";

    ParseDesiredStateBlock(
        block, (const unsigned char*)"boot-id-test", (const unsigned char*)"0000000000000001",
        parsedDesiredStateId, sizeof(parsedDesiredStateId),
        parsedDesiredState, sizeof(parsedDesiredState),
        parsedZoneBoostDurationsMs,
        &parsedHotWaterDurationMs,
        &parsedClockAdjustSeconds);

    ExpectEqLong(parsedHotWaterDurationMs, 0, "hwd defaults to 0 when the key is absent entirely");
}

static void TestParseDesiredStateBlock_BootIdMismatchIsNotApplicable(void)
{
    unsigned char parsedDesiredStateId[64];
    unsigned char parsedDesiredState[32];
    long parsedZoneBoostDurationsMs[DESIRED_STATE_ZONE_COUNT];
    long parsedHotWaterDurationMs;
    long parsedClockAdjustSeconds;

    const unsigned char* block = (const unsigned char*)
        "bi boot-id-from-before-reboot\nhw on\nid 0000000000000002\n";

    bool applicable = ParseDesiredStateBlock(
        block, (const unsigned char*)"boot-id-current", (const unsigned char*)"0000000000000001",
        parsedDesiredStateId, sizeof(parsedDesiredStateId),
        parsedDesiredState, sizeof(parsedDesiredState),
        parsedZoneBoostDurationsMs,
        &parsedHotWaterDurationMs,
        &parsedClockAdjustSeconds);

    Expect(!applicable, "a block targeting a different boot-id is not applicable");
}

static void TestParseDesiredStateBlock_StaleIdIsNotApplicable(void)
{
    unsigned char parsedDesiredStateId[64];
    unsigned char parsedDesiredState[32];
    long parsedZoneBoostDurationsMs[DESIRED_STATE_ZONE_COUNT];
    long parsedHotWaterDurationMs;
    long parsedClockAdjustSeconds;

    const unsigned char* block = (const unsigned char*)
        "bi boot-id-test\nhw on\nid 0000000000000001\n";

    bool applicable = ParseDesiredStateBlock(
        block, (const unsigned char*)"boot-id-test", (const unsigned char*)"0000000000000005",
        parsedDesiredStateId, sizeof(parsedDesiredStateId),
        parsedDesiredState, sizeof(parsedDesiredState),
        parsedZoneBoostDurationsMs,
        &parsedHotWaterDurationMs,
        &parsedClockAdjustSeconds);

    Expect(!applicable, "an id not higher than the last applied one is not applicable");
}

static void TestParseDesiredStateBlock_ZoneBoostDurations(void)
{
    unsigned char parsedDesiredStateId[64];
    unsigned char parsedDesiredState[32];
    long parsedZoneBoostDurationsMs[DESIRED_STATE_ZONE_COUNT];
    long parsedHotWaterDurationMs;
    long parsedClockAdjustSeconds;

    const unsigned char* block = (const unsigned char*)
        "bi boot-id-test\nz1 900000\nz3 1800000\nid 0000000000000002\n";

    ParseDesiredStateBlock(
        block, (const unsigned char*)"boot-id-test", (const unsigned char*)"0000000000000001",
        parsedDesiredStateId, sizeof(parsedDesiredStateId),
        parsedDesiredState, sizeof(parsedDesiredState),
        parsedZoneBoostDurationsMs,
        &parsedHotWaterDurationMs,
        &parsedClockAdjustSeconds);

    ExpectEqLong(parsedZoneBoostDurationsMs[0], 900000, "z1 parsed as 900000ms");
    ExpectEqLong(parsedZoneBoostDurationsMs[1], 0, "z2 defaults to 0 when absent");
    ExpectEqLong(parsedZoneBoostDurationsMs[2], 1800000, "z3 parsed as 1800000ms");
    ExpectEqLong(parsedZoneBoostDurationsMs[3], 0, "z4 defaults to 0 when absent");
}

static void TestParseDesiredStateBlock_ClockAdjustSeconds(void)
{
    unsigned char parsedDesiredStateId[64];
    unsigned char parsedDesiredState[32];
    long parsedZoneBoostDurationsMs[DESIRED_STATE_ZONE_COUNT];
    long parsedHotWaterDurationMs;
    long parsedClockAdjustSeconds;

    const unsigned char* block = (const unsigned char*)
        "bi boot-id-test\nca -42\nid 0000000000000002\n";

    ParseDesiredStateBlock(
        block, (const unsigned char*)"boot-id-test", (const unsigned char*)"0000000000000001",
        parsedDesiredStateId, sizeof(parsedDesiredStateId),
        parsedDesiredState, sizeof(parsedDesiredState),
        parsedZoneBoostDurationsMs,
        &parsedHotWaterDurationMs,
        &parsedClockAdjustSeconds);

    ExpectEqLong(parsedClockAdjustSeconds, -42, "ca parsed as a signed value (-42)");
}

// Mirrors QUACK.md's "Clock sync" section: ca is read regardless of
// boot-id/id gating - a stale/mismatched block still carries a usable
// clock-adjust reading, since drift doesn't depend on which boot measured
// it, and the overall "applicable" bool is about hot water/zone boosts, not
// this.
static void TestParseDesiredStateBlock_ClockAdjustSecondsIgnoresBootIdGate(void)
{
    unsigned char parsedDesiredStateId[64];
    unsigned char parsedDesiredState[32];
    long parsedZoneBoostDurationsMs[DESIRED_STATE_ZONE_COUNT];
    long parsedHotWaterDurationMs;
    long parsedClockAdjustSeconds;

    const unsigned char* block = (const unsigned char*)
        "bi boot-id-from-before-reboot\nca 42\nid 0000000000000002\n";

    bool applicable = ParseDesiredStateBlock(
        block, (const unsigned char*)"boot-id-current", (const unsigned char*)"0000000000000001",
        parsedDesiredStateId, sizeof(parsedDesiredStateId),
        parsedDesiredState, sizeof(parsedDesiredState),
        parsedZoneBoostDurationsMs,
        &parsedHotWaterDurationMs,
        &parsedClockAdjustSeconds);

    Expect(!applicable, "a boot-id mismatch is still not applicable for hot water/zone boosts");
    ExpectEqLong(parsedClockAdjustSeconds, 42, "ca is still parsed even when boot-id doesn't match");
}

static void TestParseDesiredStateBlock_ClockAdjustSecondsDefaultsToZero(void)
{
    unsigned char parsedDesiredStateId[64];
    unsigned char parsedDesiredState[32];
    long parsedZoneBoostDurationsMs[DESIRED_STATE_ZONE_COUNT];
    long parsedHotWaterDurationMs;
    long parsedClockAdjustSeconds;

    const unsigned char* block = (const unsigned char*)
        "bi boot-id-test\nhw on\nid 0000000000000002\n";

    ParseDesiredStateBlock(
        block, (const unsigned char*)"boot-id-test", (const unsigned char*)"0000000000000001",
        parsedDesiredStateId, sizeof(parsedDesiredStateId),
        parsedDesiredState, sizeof(parsedDesiredState),
        parsedZoneBoostDurationsMs,
        &parsedHotWaterDurationMs,
        &parsedClockAdjustSeconds);

    ExpectEqLong(parsedClockAdjustSeconds, 0, "ca defaults to 0 when the key is absent entirely");
}

#define TWELVE_HOURS_IN_SECONDS (12UL * 60UL * 60UL)

static void TestDecideClockSyncAction_NeverSeenAnyDesiredStateIsTooOld(void)
{
    unsigned char decision = DecideClockSyncAction(
        1000000, 0, 0, TWELVE_HOURS_IN_SECONDS,
        (const unsigned char*)"0000000000000002",
        (const unsigned char*)"");

    ExpectEqLong(decision, CLOCKSYNC_REJECT_TOOOLD, "never having seen a desired state is too old, however small uptime is");
}

static void TestDecideClockSyncAction_ExactlyAtThresholdIsStillAllowed(void)
{
    unsigned char decision = DecideClockSyncAction(
        TWELVE_HOURS_IN_SECONDS, 0, 1, TWELVE_HOURS_IN_SECONDS,
        (const unsigned char*)"0000000000000002",
        (const unsigned char*)"");

    ExpectEqLong(decision, CLOCKSYNC_PROCEED, "exactly 12h old is not yet \"more than\" 12h old");
}

static void TestDecideClockSyncAction_OneSecondPastThresholdIsTooOld(void)
{
    unsigned char decision = DecideClockSyncAction(
        TWELVE_HOURS_IN_SECONDS + 1, 0, 1, TWELVE_HOURS_IN_SECONDS,
        (const unsigned char*)"0000000000000002",
        (const unsigned char*)"");

    ExpectEqLong(decision, CLOCKSYNC_REJECT_TOOOLD, "one second past 12h old is too old");
}

static void TestDecideClockSyncAction_FreshAndDifferentIdProceeds(void)
{
    unsigned char decision = DecideClockSyncAction(
        1000000, 999999, 1, TWELVE_HOURS_IN_SECONDS,
        (const unsigned char*)"0000000000000002",
        (const unsigned char*)"0000000000000001");

    ExpectEqLong(decision, CLOCKSYNC_PROCEED, "fresh data with an id that differs from the last sync proceeds");
}

static void TestDecideClockSyncAction_SameIdAsLastSyncIsRejected(void)
{
    unsigned char decision = DecideClockSyncAction(
        1000000, 999999, 1, TWELVE_HOURS_IN_SECONDS,
        (const unsigned char*)"0000000000000002",
        (const unsigned char*)"0000000000000002");

    ExpectEqLong(decision, CLOCKSYNC_REJECT_ALREADYSYNCED, "the same id as the last successful sync is rejected, even though it's fresh");
}

static void TestDecideClockSyncAction_FirstEverSyncProceedsAgainstEmptyLastSyncedId(void)
{
    unsigned char decision = DecideClockSyncAction(
        1000000, 999999, 1, TWELVE_HOURS_IN_SECONDS,
        (const unsigned char*)"0000000000000002",
        (const unsigned char*)"");

    ExpectEqLong(decision, CLOCKSYNC_PROCEED, "the very first sync proceeds, since no id can match the empty \"never synced\" value");
}

int main(void)
{
    TestSecondsBetweenDateTimes();
    TestAddSecondsToDateTime_RoundTripsThroughSecondsBetween();
    TestGetNumDaysInMonth();
    TestCompareDateTime();
    TestParseDesiredStateBlock_HotWaterOnWithDuration();
    TestParseDesiredStateBlock_HotWaterDurationAbsentDefaultsToZero();
    TestParseDesiredStateBlock_BootIdMismatchIsNotApplicable();
    TestParseDesiredStateBlock_StaleIdIsNotApplicable();
    TestParseDesiredStateBlock_ZoneBoostDurations();
    TestParseDesiredStateBlock_ClockAdjustSeconds();
    TestParseDesiredStateBlock_ClockAdjustSecondsIgnoresBootIdGate();
    TestParseDesiredStateBlock_ClockAdjustSecondsDefaultsToZero();
    TestDecideClockSyncAction_NeverSeenAnyDesiredStateIsTooOld();
    TestDecideClockSyncAction_ExactlyAtThresholdIsStillAllowed();
    TestDecideClockSyncAction_OneSecondPastThresholdIsTooOld();
    TestDecideClockSyncAction_FreshAndDifferentIdProceeds();
    TestDecideClockSyncAction_SameIdAsLastSyncIsRejected();
    TestDecideClockSyncAction_FirstEverSyncProceedsAgainstEmptyLastSyncedId();

    if (g_failureCount == 0)
    {
        printf("\nAll tests passed.\n");
    }
    else
    {
        printf("\n%d test(s) failed.\n", g_failureCount);
    }

    return g_failureCount;
}
