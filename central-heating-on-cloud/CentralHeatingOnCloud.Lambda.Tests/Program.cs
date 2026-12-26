// Plain hand-written asserts, no test framework - mirrors
// Simulator/CommonTests/main.c's own reasoning: these are small, pure,
// scalar-in/scalar-out functions, and a framework would be more ceremony
// than the thing it's testing.
//
// Exit code is the number of failures (0 = all passed).

using CentralHeatingOnCloud.Lambda;

var failureCount = 0;

void ExpectEqual(long? actual, long? expected, string description)
{
    if (actual == expected)
    {
        Console.WriteLine($"PASS: {description}");
    }
    else
    {
        Console.WriteLine($"FAIL: {description} (expected {expected}, got {actual})");
        failureCount++;
    }
}

// A summer instant, well inside BST (UTC+1) - a Pico reporting the same
// wall-clock reading as UTC (i.e. believing it's still on UTC/GMT) should
// show up as 1 hour (3600s) behind.
var summerUtcNow = new DateTimeOffset(2026, 7, 15, 12, 0, 0, TimeSpan.Zero);
ExpectEqual(
    ClockSync.ComputeAdjustSeconds(summerUtcNow, "2026-07-15T12:00:00"),
    3600,
    "BST: Pico stuck on UTC is reported 3600s behind");

// A winter instant, GMT (UTC+0) - no DST offset in play, so a Pico exactly
// matching UTC should need no adjustment at all.
var winterUtcNow = new DateTimeOffset(2026, 1, 15, 12, 0, 0, TimeSpan.Zero);
ExpectEqual(
    ClockSync.ComputeAdjustSeconds(winterUtcNow, "2026-01-15T12:00:00"),
    0,
    "GMT: Pico matching UTC needs no adjustment");

// A Pico clock running fast (ahead of real time) comes back negative, not
// just unsigned drift - sign matters, since QUACK.md's "ca" is "add this
// many seconds", and a fast clock needs seconds subtracted.
ExpectEqual(
    ClockSync.ComputeAdjustSeconds(winterUtcNow, "2026-01-15T12:05:00"),
    -300,
    "A Pico clock running 5 minutes fast comes back as a negative delta");

// No heartbeat ever recorded (null) - the caller must get "nothing to go
// on" back, not a crash or a nonsense delta against a zero/default time.
ExpectEqual(
    ClockSync.ComputeAdjustSeconds(winterUtcNow, null),
    null,
    "Missing pico-reported time yields no adjustment");

// Malformed/unparseable value - same "nothing to go on" contract as null,
// never a thrown exception bringing down an unrelated zone-boost write.
ExpectEqual(
    ClockSync.ComputeAdjustSeconds(winterUtcNow, "not-a-timestamp"),
    null,
    "Unparseable pico-reported time yields no adjustment");

Console.WriteLine(failureCount == 0 ? "All tests passed." : $"{failureCount} test(s) failed.");
return failureCount;
