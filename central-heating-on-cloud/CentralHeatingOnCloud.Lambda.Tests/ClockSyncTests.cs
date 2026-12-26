using Xunit;

namespace CentralHeatingOnCloud.Lambda.Tests;

public class ClockSyncTests
{
    // A summer instant, well inside BST (UTC+1) - a Pico reporting the same
    // wall-clock reading as UTC (i.e. believing it's still on UTC/GMT)
    // should show up as 1 hour (3600s) behind.
    [Fact]
    public void BstPicoStuckOnUtcIsReported3600SecondsBehind()
    {
        var summerUtcNow = new DateTimeOffset(2026, 7, 15, 12, 0, 0, TimeSpan.Zero);
        Assert.Equal(3600, ClockSync.ComputeAdjustSeconds(summerUtcNow, "2026-07-15T12:00:00"));
    }

    // A winter instant, GMT (UTC+0) - no DST offset in play, so a Pico
    // exactly matching UTC should need no adjustment at all.
    [Fact]
    public void GmtPicoMatchingUtcNeedsNoAdjustment()
    {
        var winterUtcNow = new DateTimeOffset(2026, 1, 15, 12, 0, 0, TimeSpan.Zero);
        Assert.Equal(0, ClockSync.ComputeAdjustSeconds(winterUtcNow, "2026-01-15T12:00:00"));
    }

    // A Pico clock running fast (ahead of real time) comes back negative,
    // not just unsigned drift - sign matters, since QUACK.md's "ca" is "add
    // this many seconds", and a fast clock needs seconds subtracted.
    [Fact]
    public void FastPicoClockComesBackAsNegativeDelta()
    {
        var winterUtcNow = new DateTimeOffset(2026, 1, 15, 12, 0, 0, TimeSpan.Zero);
        Assert.Equal(-300, ClockSync.ComputeAdjustSeconds(winterUtcNow, "2026-01-15T12:05:00"));
    }

    // No heartbeat ever recorded (null) - the caller must get "nothing to
    // go on" back, not a crash or a nonsense delta against a zero/default
    // time.
    [Fact]
    public void MissingPicoReportedTimeYieldsNoAdjustment()
    {
        var winterUtcNow = new DateTimeOffset(2026, 1, 15, 12, 0, 0, TimeSpan.Zero);
        Assert.Null(ClockSync.ComputeAdjustSeconds(winterUtcNow, null));
    }

    // Malformed/unparseable value - same "nothing to go on" contract as
    // null, never a thrown exception bringing down an unrelated zone-boost
    // write.
    [Fact]
    public void UnparseablePicoReportedTimeYieldsNoAdjustment()
    {
        var winterUtcNow = new DateTimeOffset(2026, 1, 15, 12, 0, 0, TimeSpan.Zero);
        Assert.Null(ClockSync.ComputeAdjustSeconds(winterUtcNow, "not-a-timestamp"));
    }
}
