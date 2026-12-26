using System.Globalization;

namespace CentralHeatingOnCloud.Lambda;

// Pure, side-effect-free so it's independently unit-testable (see
// CentralHeatingOnCloud.Lambda.Tests) - the actual S3 read-modify-write that
// uses this lives in Routes.UpdateDesiredStateAsync.
public static class ClockSync
{
    // "Europe/London", not a fixed offset - the whole point of this feature
    // is correcting for the Pico's RTC not knowing about BST/GMT transitions
    // (see QUACK.md's "Clock sync" section), so getting that part wrong here
    // would defeat it.
    public static readonly TimeZoneInfo UkTimeZone = TimeZoneInfo.FindSystemTimeZoneById("Europe/London");

    // picoReportedTime is QUACK's outbound "time" field - naive local time,
    // no offset (see DateTime.c's FormatIso8601DateTime: "yyyy-MM-ddTHH:mm:ss").
    // Returns null when it's missing or doesn't parse, rather than throwing -
    // callers (Routes.UpdateDesiredStateAsync) should just leave
    // ClockAdjustSeconds at whatever it was already, not blow up the whole
    // write over one unreadable status row.
    //
    // Positive means the Pico is behind UK time and should move its clock
    // forward - see QUACK.md's "ca" row.
    public static long? ComputeAdjustSeconds(DateTimeOffset utcNow, string? picoReportedTime)
    {
        if (string.IsNullOrWhiteSpace(picoReportedTime))
        {
            return null;
        }

        if (!DateTime.TryParseExact(
            picoReportedTime,
            "yyyy-MM-ddTHH:mm:ss",
            CultureInfo.InvariantCulture,
            DateTimeStyles.None,
            out var picoTime))
        {
            return null;
        }

        var ukNow = TimeZoneInfo.ConvertTime(utcNow, UkTimeZone).DateTime;
        return (long)Math.Round((ukNow - picoTime).TotalSeconds);
    }
}
