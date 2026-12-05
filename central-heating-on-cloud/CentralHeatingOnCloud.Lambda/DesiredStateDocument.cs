namespace CentralHeatingOnCloud.Lambda;

// In-memory model of the single desired-state S3 object (QUACK.md's inbound
// block: boot-id, desired-state, zone-boost-1..5, desired-state-id). One
// shared desired-state-id versions the whole document as one atomic
// snapshot rather than one id per field - simplest for the Pico, which just
// compares a single id and applies the whole thing.
public sealed class DesiredStateDocument
{
    public const int ZoneCount = 5;

    // The wire/document key names (QUACK.md's inbound block) - pulled out
    // so Parse and Serialize can't drift out of sync with each other.
    private const string BootIdKey = "boot-id";
    private const string DesiredStateKey = "desired-state";
    private const string DesiredStateRequestedAtKey = "desired-state-requested-at";
    private const string DesiredStateIdKey = "desired-state-id";
    private const string ZoneBoostKeyPrefix = "zone-boost-";
    private const string RequestedAtKeySuffix = "-requested-at";

    public string BootId { get; set; } = "";
    public string HotWater { get; set; } = "none"; // none|on|off

    // Milliseconds to boost the zone for, applied once by the Pico on
    // receipt (mirrors StartHotWater()'s AddSecondsToDateTime pattern) -
    // deliberately not an absolute until-timestamp, since that would mean
    // comparing a UTC epoch-ms minted here against the Pico's own RTC,
    // which is set by hand with no NTP/timezone guarantee. 0 = not boosted.
    public long[] ZoneBoostDurationMs { get; } = new long[ZoneCount];

    // Backend-only bookkeeping (the Pico's parser never looks for these
    // keys, so it's safe to add them without touching firmware) - when
    // each override was actually requested, by this Lambda's own clock.
    // Used solely by ExpireStaleEntries below; never compared against the
    // Pico's RTC.
    public DateTimeOffset? HotWaterRequestedAtUtc { get; set; }
    public DateTimeOffset?[] ZoneBoostRequestedAtUtc { get; } = new DateTimeOffset?[ZoneCount];

    // Mirrors the real durations applied on receipt (StartHotWater()'s
    // hardcoded 3600s, and ZoneBoostMinutes in Routes.cs) plus a grace
    // buffer, so a value that's been sitting here for far longer than it
    // could ever legitimately still be in effect gets cleared before any
    // write goes out - see ExpireStaleEntries.
    public static readonly TimeSpan HotWaterOnDuration = TimeSpan.FromHours(1);
    public static readonly TimeSpan ExpiryGrace = TimeSpan.FromMinutes(10);

    // Mirrors QUACK.md's own encoding rules: one "key value" per line, key
    // is the first whitespace-delimited token. desired-state-id is
    // deliberately not read back - a fresh one is minted on every write,
    // never carried forward from the object being read.
    public static DesiredStateDocument Parse(string text)
    {
        var doc = new DesiredStateDocument();

        foreach (var rawLine in text.Split('\n'))
        {
            var line = rawLine.TrimEnd('\r');
            var spaceIndex = line.IndexOf(' ');
            if (spaceIndex < 0)
            {
                continue;
            }

            var key = line[..spaceIndex];
            var value = line[(spaceIndex + 1)..];

            if (key == BootIdKey)
            {
                doc.BootId = value;
            }
            else if (key == DesiredStateKey)
            {
                doc.HotWater = value;
            }
            else if (key == DesiredStateRequestedAtKey)
            {
                doc.HotWaterRequestedAtUtc = ParseTimestampOrNull(value);
            }
            else if (key.StartsWith(ZoneBoostKeyPrefix, StringComparison.Ordinal)
                && key.EndsWith(RequestedAtKeySuffix, StringComparison.Ordinal)
                && int.TryParse(key.AsSpan(ZoneBoostKeyPrefix.Length, key.Length - ZoneBoostKeyPrefix.Length - RequestedAtKeySuffix.Length), out var boostedZone)
                && boostedZone is >= 1 and <= ZoneCount)
            {
                doc.ZoneBoostRequestedAtUtc[boostedZone - 1] = ParseTimestampOrNull(value);
            }
            else if (key.StartsWith(ZoneBoostKeyPrefix, StringComparison.Ordinal)
                && int.TryParse(key.AsSpan(ZoneBoostKeyPrefix.Length), out var zone)
                && zone is >= 1 and <= ZoneCount
                && long.TryParse(value, out var durationMs))
            {
                doc.ZoneBoostDurationMs[zone - 1] = durationMs;
            }
        }

        return doc;
    }

    private static DateTimeOffset? ParseTimestampOrNull(string value) =>
        DateTimeOffset.TryParse(
            value,
            System.Globalization.CultureInfo.InvariantCulture,
            System.Globalization.DateTimeStyles.RoundtripKind,
            out var parsed)
            ? parsed
            : null;

    private static string FormatTimestampOrEmpty(DateTimeOffset? value) => value?.ToString("o") ?? "";

    // Backend-only cleanup: a zone boost or hot-water override that's sat
    // unclaimed for longer than it could ever legitimately still be in
    // effect - e.g. because the Pico was off or rebooted while it was
    // issued - gets cleared back to "not requested" here, before the next
    // write goes out. Without this, that stale non-zero value would sit in
    // the document indefinitely and could get freshly re-armed from
    // scratch the moment the Pico catches up (its own "only act on a real
    // transition" tracking resets to zero on every reboot, but this
    // document doesn't). A value with no recorded request time at all
    // predates this check and is left alone - there's no baseline to
    // judge it stale against.
    public void ExpireStaleEntries(DateTimeOffset now)
    {
        if (HotWater == "on" && HotWaterRequestedAtUtc is { } hotWaterRequestedAt
            && now - hotWaterRequestedAt > HotWaterOnDuration + ExpiryGrace)
        {
            HotWater = "none";
            HotWaterRequestedAtUtc = null;
        }

        for (var i = 0; i < ZoneCount; i++)
        {
            if (ZoneBoostDurationMs[i] != 0 && ZoneBoostRequestedAtUtc[i] is { } zoneRequestedAt
                && now - zoneRequestedAt > TimeSpan.FromMilliseconds(ZoneBoostDurationMs[i]) + ExpiryGrace)
            {
                ZoneBoostDurationMs[i] = 0;
                ZoneBoostRequestedAtUtc[i] = null;
            }
        }
    }

    public string Serialize(string desiredStateId)
    {
        var text = new System.Text.StringBuilder();
        text.Append(BootIdKey).Append(' ').Append(BootId).Append('\n');
        text.Append(DesiredStateKey).Append(' ').Append(HotWater).Append('\n');
        text.Append(DesiredStateRequestedAtKey).Append(' ').Append(FormatTimestampOrEmpty(HotWaterRequestedAtUtc)).Append('\n');

        for (var i = 0; i < ZoneBoostDurationMs.Length; i++)
        {
            text.Append(ZoneBoostKeyPrefix).Append(i + 1).Append(' ').Append(ZoneBoostDurationMs[i]).Append('\n');
            text.Append(ZoneBoostKeyPrefix).Append(i + 1).Append(RequestedAtKeySuffix).Append(' ').Append(FormatTimestampOrEmpty(ZoneBoostRequestedAtUtc[i])).Append('\n');
        }

        text.Append(DesiredStateIdKey).Append(' ').Append(desiredStateId).Append('\n');
        return text.ToString();
    }
}
