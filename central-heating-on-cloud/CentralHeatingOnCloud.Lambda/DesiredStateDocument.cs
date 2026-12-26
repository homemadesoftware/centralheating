namespace CentralHeatingOnCloud.Lambda;

// In-memory model of the single desired-state S3 object (QUACK.md's inbound
// block: bi, hw, z1..z5, ca, id, then -o- and backend-only bookkeeping). One
// shared desired-state-id versions the whole document as one atomic
// snapshot rather than one id per field - simplest for the Pico, which just
// compares a single id and applies the whole thing.
public sealed class DesiredStateDocument
{
    public const int ZoneCount = 5;

    // Wire keys for the fields the Pico actually parses - deliberately
    // two letters. These are the only bytes that ever survive the hop from
    // the hub to the Pico over UDP (udp-lambda-bridge/DesiredStateReader.c
    // truncates everything from BookkeepingSeparator onward before relaying
    // it on), and that hop's receive buffer is tiny - see
    // pico-central-heating/network_io.c's on_recv, which caps a received
    // UDP payload at 255 bytes. Every byte here is budgeted against that,
    // not against anything S3/Lambda-side.
    private const string BootIdKey = "bi";
    private const string DesiredStateKey = "hw";
    private const string HotWaterDurationKey = "hwd";
    private const string DesiredStateIdKey = "id";
    private const string ZoneBoostKeyPrefix = "z";
    private const string ClockAdjustKey = "ca";

    // Everything from this line onward never reaches the Pico (see above),
    // so there's no byte budget to respect past this point - keys and
    // timestamps here are deliberately left in full, readable form for
    // whenever a human is looking at the raw S3 object.
    private const string BookkeepingSeparator = "-o-";
    private const string DesiredStateRequestedAtKey = "desired-state-requested-at";
    private const string ZoneBoostRequestedAtKeyPrefix = "zone-boost-";
    private const string ZoneBoostRequestedAtKeySuffix = "-requested-at";

    public string BootId { get; set; } = "";
    public string HotWater { get; set; } = "none"; // none|on|off

    // The desired-state-id this document was actually read with, for
    // diagnostics display only (see Routes.MapLatestStatus) - Serialize
    // below always takes the id it writes as an explicit parameter instead
    // of reading this back, so a stale/display-only value here can never
    // leak into a write.
    public string? ObservedDesiredStateId { get; private set; }

    // Milliseconds to boost hot water for when HotWater is "on" - same
    // duration-not-timestamp reasoning as ZoneBoostDurationMs below. 0 means
    // "not client-supplied"; the Pico itself falls back to a fixed 30-minute
    // default in that case (see QUACK.md's hwd row), and ExpireStaleEntries
    // mirrors that same fallback below so this document's own notion of
    // "could this still legitimately be active" agrees with the firmware's.
    public long HotWaterDurationMs { get; set; }

    // Milliseconds to boost the zone for, applied once by the Pico on
    // receipt (mirrors StartHotWater()'s AddSecondsToDateTime pattern) -
    // deliberately not an absolute until-timestamp, since that would mean
    // comparing a UTC epoch-ms minted here against the Pico's own RTC,
    // which is set by hand with no NTP/timezone guarantee. 0 = not boosted.
    public long[] ZoneBoostDurationMs { get; } = new long[ZoneCount];

    // How many seconds the Pico's own clock is currently believed to be off
    // by - recomputed by Routes.UpdateDesiredStateAsync on every write, for
    // whatever reason that write happened (a zone boost, a hot-water
    // override - there's no dedicated write just for this). Unlike every
    // other field above, the Pico never applies this automatically: see
    // QUACK.md's "Clock sync" section for why. Persisted across writes
    // (unlike ObservedDesiredStateId) precisely so it's still a good
    // correction even if the Pico's own "Sync Clock" menu action is pressed
    // a while after the last write that happened to refresh it - drift
    // accumulates over weeks, not seconds.
    public long ClockAdjustSeconds { get; set; }

    // Backend-only bookkeeping (the Pico never sees these at all - see
    // BookkeepingSeparator above) - when each override was actually
    // requested, by this Lambda's own clock. Used solely by
    // ExpireStaleEntries below; never compared against the Pico's RTC.
    public DateTimeOffset? HotWaterRequestedAtUtc { get; set; }
    public DateTimeOffset?[] ZoneBoostRequestedAtUtc { get; } = new DateTimeOffset?[ZoneCount];

    // Fallback used by ExpireStaleEntries when HotWaterDurationMs is 0 (an
    // override requested before a duration was ever client-supplied) -
    // mirrors the Pico's own hwd-absent fallback (see HotWaterDurationMs
    // above), not an independent guess.
    public static readonly TimeSpan DefaultHotWaterOnDuration = TimeSpan.FromMinutes(30);
    public static readonly TimeSpan ExpiryGrace = TimeSpan.FromMinutes(10);

    // Mirrors QUACK.md's own encoding rules: one "key value" per line, key
    // is the first whitespace-delimited token. id (desired-state-id) is
    // captured into ObservedDesiredStateId for display only - a fresh one
    // is always minted on every write (see Serialize), never carried
    // forward from the object being read. Line order doesn't
    // matter to this parser - BookkeepingSeparator is only meaningful to
    // udp-lambda-bridge, which truncates there before the Pico ever sees
    // it; here it's just a line that matches no known key and is ignored.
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
            else if (key == HotWaterDurationKey && long.TryParse(value, out var hotWaterDurationMs))
            {
                doc.HotWaterDurationMs = hotWaterDurationMs;
            }
            else if (key == DesiredStateIdKey)
            {
                doc.ObservedDesiredStateId = value;
            }
            else if (key == ClockAdjustKey && long.TryParse(value, out var clockAdjustSeconds))
            {
                doc.ClockAdjustSeconds = clockAdjustSeconds;
            }
            else if (key == DesiredStateRequestedAtKey)
            {
                doc.HotWaterRequestedAtUtc = ParseTimestampOrNull(value);
            }
            else if (key.StartsWith(ZoneBoostRequestedAtKeyPrefix, StringComparison.Ordinal)
                && key.EndsWith(ZoneBoostRequestedAtKeySuffix, StringComparison.Ordinal)
                && int.TryParse(key.AsSpan(ZoneBoostRequestedAtKeyPrefix.Length, key.Length - ZoneBoostRequestedAtKeyPrefix.Length - ZoneBoostRequestedAtKeySuffix.Length), out var boostedZone)
                && boostedZone is >= 1 and <= ZoneCount)
            {
                doc.ZoneBoostRequestedAtUtc[boostedZone - 1] = ParseTimestampOrNull(value);
            }
            else if (key.Length == 2
                && key.StartsWith(ZoneBoostKeyPrefix, StringComparison.Ordinal)
                && key[1] is >= '1' and <= '9'
                && long.TryParse(value, out var durationMs))
            {
                var zone = key[1] - '0';
                if (zone <= ZoneCount)
                {
                    doc.ZoneBoostDurationMs[zone - 1] = durationMs;
                }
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

    // Appends nothing at all when value is null, rather than a key with an
    // empty value - Parse already treats a missing key the same as null,
    // and there's no reason to clutter the bookkeeping tail with lines
    // that carry no information.
    private static void AppendTimestampLine(System.Text.StringBuilder text, string key, DateTimeOffset? value)
    {
        if (value is { } present)
        {
            text.Append(key).Append(' ').Append(present.ToString("o")).Append('\n');
        }
    }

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
        if (HotWater == "on" && HotWaterRequestedAtUtc is { } hotWaterRequestedAt)
        {
            var effectiveDuration = HotWaterDurationMs > 0 ? TimeSpan.FromMilliseconds(HotWaterDurationMs) : DefaultHotWaterOnDuration;
            if (now - hotWaterRequestedAt > effectiveDuration + ExpiryGrace)
            {
                HotWater = "none";
                HotWaterRequestedAtUtc = null;
                HotWaterDurationMs = 0;
            }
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
        text.Append(HotWaterDurationKey).Append(' ').Append(HotWaterDurationMs).Append('\n');

        for (var i = 0; i < ZoneBoostDurationMs.Length; i++)
        {
            text.Append(ZoneBoostKeyPrefix).Append(i + 1).Append(' ').Append(ZoneBoostDurationMs[i]).Append('\n');
        }

        text.Append(ClockAdjustKey).Append(' ').Append(ClockAdjustSeconds).Append('\n');
        text.Append(DesiredStateIdKey).Append(' ').Append(desiredStateId).Append('\n');

        text.Append(BookkeepingSeparator).Append('\n');
        AppendTimestampLine(text, DesiredStateRequestedAtKey, HotWaterRequestedAtUtc);
        for (var i = 0; i < ZoneBoostRequestedAtUtc.Length; i++)
        {
            AppendTimestampLine(text, $"{ZoneBoostRequestedAtKeyPrefix}{i + 1}{ZoneBoostRequestedAtKeySuffix}", ZoneBoostRequestedAtUtc[i]);
        }

        return text.ToString();
    }
}
