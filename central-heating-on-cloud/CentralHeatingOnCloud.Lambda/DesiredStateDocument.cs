namespace CentralHeatingOnCloud.Lambda;

// In-memory model of the single desired-state S3 object (QUACK.md's inbound
// block: boot-id, desired-state, zone-boost-1..5, desired-state-id). One
// shared desired-state-id versions the whole document as one atomic
// snapshot rather than one id per field - simplest for the Pico, which just
// compares a single id and applies the whole thing.
public sealed class DesiredStateDocument
{
    public const int ZoneCount = 5;

    public string BootId { get; set; } = "";
    public string HotWater { get; set; } = "none"; // none|on|off
    public long[] ZoneBoostUntilMs { get; } = new long[ZoneCount]; // epoch-ms, 0 = not boosted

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

            if (key == "boot-id")
            {
                doc.BootId = value;
            }
            else if (key == "desired-state")
            {
                doc.HotWater = value;
            }
            else if (key.StartsWith("zone-boost-", StringComparison.Ordinal)
                && int.TryParse(key.AsSpan("zone-boost-".Length), out var zone)
                && zone is >= 1 and <= ZoneCount
                && long.TryParse(value, out var untilMs))
            {
                doc.ZoneBoostUntilMs[zone - 1] = untilMs;
            }
        }

        return doc;
    }

    public string Serialize(string desiredStateId)
    {
        var text = new System.Text.StringBuilder();
        text.Append("boot-id ").Append(BootId).Append('\n');
        text.Append("desired-state ").Append(HotWater).Append('\n');

        for (var i = 0; i < ZoneBoostUntilMs.Length; i++)
        {
            text.Append("zone-boost-").Append(i + 1).Append(' ').Append(ZoneBoostUntilMs[i]).Append('\n');
        }

        text.Append("desired-state-id ").Append(desiredStateId).Append('\n');
        return text.ToString();
    }
}
