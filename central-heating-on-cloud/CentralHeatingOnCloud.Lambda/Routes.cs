using Amazon.DynamoDBv2;
using Amazon.DynamoDBv2.Model;
using Amazon.S3;
using Amazon.S3.Model;

namespace CentralHeatingOnCloud.Lambda;

public static class Routes
{
    // Placeholder until there's a real way to identify which device sent a
    // given status — nothing in QUACK's outbound fields does today. See
    // AWS-BACKEND-SPEC.md §5.
    private const string Origin = "central-heating";

    private static readonly AmazonDynamoDBClient DynamoDb = new();
    private static readonly AmazonS3Client S3 = new();

    private const int MaxDesiredStateWriteAttempts = 3;

    // The only two durations the app's UI ever offers (see wwwroot) -
    // kept as an explicit allow-list rather than any positive number so a
    // malformed or hand-crafted request can't arm a boost for an
    // arbitrary length of time.
    private static readonly int[] AllowedBoostMinutes = [15, 30];

    public static void MapAll(WebApplication app)
    {
        MapStatusIngest(app);
        MapMintDesiredStateUrl(app);
        MapLatestStatus(app);
        MapSetDesiredState(app);
    }

    // Receives the QUACK heartbeat/status payload udp-lambda-bridge forwards
    // from the Pico, as the raw QUACK wire text (key-value lines, not JSON —
    // see pico-central-heating/QUACK.md) and records it as one item in
    // STATUS_TABLE_NAME. API Gateway enforces the write API key before this
    // ever runs (infrastructure/apigateway.tf) — no app-level auth here.
    private static void MapStatusIngest(WebApplication app)
    {
        var tableName = Environment.GetEnvironmentVariable("STATUS_TABLE_NAME")
            ?? throw new InvalidOperationException("STATUS_TABLE_NAME environment variable is required.");

        app.MapPost("/status", async (HttpRequest request) =>
        {
            using var reader = new StreamReader(request.Body);
            var body = await reader.ReadToEndAsync();

            // Everything is stored as a string, deliberately — some fields
            // that look numeric (uptime, temperature) can legitimately carry
            // a non-numeric sentinel like "NO_READING", so there is no
            // field where a Number type is actually safe.
            var item = new Dictionary<string, AttributeValue>();
            foreach (var (key, value) in ParseQuackPayload(body))
            {
                item[key] = new AttributeValue { S = value };
            }

            // Assigned after the parsed fields, not before, so a stray QUACK
            // key can never overwrite these even if the protocol grows a
            // field with a colliding name.
            var now = DateTimeOffset.UtcNow;
            item["origin"] = new AttributeValue { S = Origin };
            item["received_at"] = new AttributeValue { S = now.ToString("yyyy-MM-ddTHH:mm:ss.fffZ") };
            item["expires_at"] = new AttributeValue { N = now.AddDays(90).ToUnixTimeSeconds().ToString() };

            await DynamoDb.PutItemAsync(new PutItemRequest
            {
                TableName = tableName,
                Item = item,
            });

            return Results.Ok();
        });
    }

    // QUACK.md's own definition: one `key value` pair per line, the key is
    // the first whitespace-delimited token, the value is everything after
    // the first space to the end of the line. Unknown/extra keys are kept,
    // not dropped — mirrors QUACK.md's own "unknown keys are ignored [by
    // the Pico], not treated as an error" forward-compatibility stance.
    // Malformed lines (no space) are skipped rather than failing the whole
    // request.
    private static Dictionary<string, string> ParseQuackPayload(string body)
    {
        var fields = new Dictionary<string, string>();

        foreach (var rawLine in body.Split('\n'))
        {
            var line = rawLine.TrimEnd('\r');
            if (line.Length == 0)
            {
                continue;
            }

            var spaceIndex = line.IndexOf(' ');
            if (spaceIndex < 0)
            {
                continue;
            }

            var key = line[..spaceIndex];
            var value = line[(spaceIndex + 1)..];
            fields[key] = value;
        }

        return fields;
    }

    // Mints a presigned S3 GET URL for the current desired-state object so the
    // hub can poll S3 directly afterwards, with no further Lambda involvement
    // (see AWS-BACKEND-SPEC.md §2, "How the hub polls for desired state").
    // Response is the URL alone, as plain text — deliberately not JSON, so
    // the hub's C client needs no parsing at all, just to GET whatever body
    // it gets back. Fully decoupled from the write path: no shared state,
    // no shared response shape.
    //
    // Presigning is a local SigV4 computation using the Lambda's own
    // credentials, not a real call to AWS — it succeeds even before
    // anything has ever called MapSetDesiredState below. The hub just gets
    // a 404 when it actually polls, which is fine — indistinguishable from
    // desired-state: none from the hub's point of view.
    private static void MapMintDesiredStateUrl(WebApplication app)
    {
        var bucket = Environment.GetEnvironmentVariable("DESIRED_STATE_BUCKET")
            ?? throw new InvalidOperationException("DESIRED_STATE_BUCKET environment variable is required.");
        var key = Environment.GetEnvironmentVariable("DESIRED_STATE_KEY")
            ?? throw new InvalidOperationException("DESIRED_STATE_KEY environment variable is required.");
        var ttlSeconds = int.Parse(Environment.GetEnvironmentVariable("PRESIGNED_URL_TTL_SECONDS")
            ?? throw new InvalidOperationException("PRESIGNED_URL_TTL_SECONDS environment variable is required."));

        app.MapGet("/desired-state-url", () =>
        {
            var url = S3.GetPreSignedURL(new GetPreSignedUrlRequest
            {
                BucketName = bucket,
                Key = key,
                Verb = HttpVerb.GET,
                Protocol = Protocol.HTTPS,
                Expires = DateTime.UtcNow.AddSeconds(ttlSeconds),
            });

            return Results.Text(url, "text/plain");
        });
    }

    // For the future Android app: the most recent status item, as JSON
    // (unlike the hub-facing routes above, which deliberately avoid it) —
    // a phone app has no reason to hand-parse QUACK wire text. Uses the
    // same app-facing API key as MapSetDesiredState below (see
    // infrastructure/apigateway.tf's "app" API).
    //
    // Also nests the current desired-state document (what's actually
    // requested right now) under "desired-state" - deliberately the same
    // response as the status row (what the Pico last reported), not a
    // separate route, so the PWA's diagnostics panel can show both without
    // a second poll or a second apigateway.tf route. These are two
    // genuinely different sources of truth (see
    // DesiredStateDocument.ObservedDesiredStateId) - callers should treat
    // them as such, not merge them.
    private static void MapLatestStatus(WebApplication app)
    {
        var tableName = Environment.GetEnvironmentVariable("STATUS_TABLE_NAME")
            ?? throw new InvalidOperationException("STATUS_TABLE_NAME environment variable is required.");
        var bucket = Environment.GetEnvironmentVariable("DESIRED_STATE_BUCKET")
            ?? throw new InvalidOperationException("DESIRED_STATE_BUCKET environment variable is required.");
        var key = Environment.GetEnvironmentVariable("DESIRED_STATE_KEY")
            ?? throw new InvalidOperationException("DESIRED_STATE_KEY environment variable is required.");

        app.MapGet("/status/latest", async () =>
        {
            var response = await DynamoDb.QueryAsync(new QueryRequest
            {
                TableName = tableName,
                KeyConditionExpression = "origin = :origin",
                ExpressionAttributeValues = new Dictionary<string, AttributeValue>
                {
                    [":origin"] = new AttributeValue { S = Origin },
                },
                ScanIndexForward = false, // received_at descending - newest item first
                Limit = 1,
            });

            if (response.Items.Count == 0)
            {
                return Results.NotFound();
            }

            // Every attribute is either S or N (see MapStatusIngest) and
            // both are string-typed in the SDK, so this loses nothing.
            var fields = response.Items[0].ToDictionary(pair => pair.Key, pair => (object?)(pair.Value.S ?? pair.Value.N));

            DesiredStateDocument desiredState;
            try
            {
                var existing = await S3.GetObjectAsync(bucket, key);
                using var reader = new StreamReader(existing.ResponseStream);
                desiredState = DesiredStateDocument.Parse(await reader.ReadToEndAsync());
            }
            catch (AmazonS3Exception ex) when (ex.StatusCode == System.Net.HttpStatusCode.NotFound)
            {
                desiredState = new DesiredStateDocument();
            }

            fields["desired-state"] = new
            {
                id = desiredState.ObservedDesiredStateId,
                boot_id = desiredState.BootId,
                hw = desiredState.HotWater,
                hwd = desiredState.HotWaterDurationMs,
                hw_requested_at = desiredState.HotWaterRequestedAtUtc,
                z1 = desiredState.ZoneBoostDurationMs[0],
                z2 = desiredState.ZoneBoostDurationMs[1],
                z3 = desiredState.ZoneBoostDurationMs[2],
                z4 = desiredState.ZoneBoostDurationMs[3],
                z5 = desiredState.ZoneBoostDurationMs[4],
                z1_requested_at = desiredState.ZoneBoostRequestedAtUtc[0],
                z2_requested_at = desiredState.ZoneBoostRequestedAtUtc[1],
                z3_requested_at = desiredState.ZoneBoostRequestedAtUtc[2],
                z4_requested_at = desiredState.ZoneBoostRequestedAtUtc[3],
                z5_requested_at = desiredState.ZoneBoostRequestedAtUtc[4],
            };

            return Results.Json(fields);
        });
    }

    // Accepts a partial update to the desired state as JSON from the
    // future Android app and merges it into the single desired-state
    // object in S3 (still no bucket versioning - see s3.tf) via
    // UpdateDesiredStateAsync below. "Desired state" is one concept - the
    // state the hub wants the Pico to converge to - covering both hot
    // water and all 5 zones; this is deliberately one endpoint for all of
    // it rather than a separate route per axis, since a request only ever
    // touches one part of it at a time: either DesiredState (hot water) or
    // Zone (+ optional Cancel) is set, never both. Fully decoupled from the
    // read path above - the hub just sees a new object next time it polls,
    // with no idea a write even happened.
    //
    // Requires the target boot-id (see QUACK.md) so the Pico only acts on a
    // command issued against its current boot - the app is expected to have
    // just read it off GET /status/latest before calling this, so it's
    // always targeting whatever's actually running right now.
    private static void MapSetDesiredState(WebApplication app)
    {
        var bucket = Environment.GetEnvironmentVariable("DESIRED_STATE_BUCKET")
            ?? throw new InvalidOperationException("DESIRED_STATE_BUCKET environment variable is required.");
        var key = Environment.GetEnvironmentVariable("DESIRED_STATE_KEY")
            ?? throw new InvalidOperationException("DESIRED_STATE_KEY environment variable is required.");
        var tableName = Environment.GetEnvironmentVariable("STATUS_TABLE_NAME")
            ?? throw new InvalidOperationException("STATUS_TABLE_NAME environment variable is required.");

        app.MapPost("/desired-state", async (SetDesiredStateRequest request) =>
        {
            if (string.IsNullOrWhiteSpace(request.BootId))
            {
                return Results.BadRequest("boot-id is required - read it off GET /status/latest first");
            }

            if (request.Zone is int zone)
            {
                if (zone is < 1 or > DesiredStateDocument.ZoneCount)
                {
                    return Results.BadRequest($"zone must be between 1 and {DesiredStateDocument.ZoneCount}");
                }

                long durationMs = 0;
                if (!request.Cancel)
                {
                    if (request.DurationMinutes is not int zoneDurationMinutes || !AllowedBoostMinutes.Contains(zoneDurationMinutes))
                    {
                        return Results.BadRequest($"duration-minutes is required and must be one of: {string.Join(", ", AllowedBoostMinutes)}");
                    }

                    // A length of time, not a target timestamp - see
                    // QUACK.md's "Zone boost" section: the Pico applies it
                    // once, counting from its own clock, so expiry is
                    // Pico-owned and never depends on comparing this
                    // Lambda's UTC clock against the Pico's separately-set
                    // RTC.
                    durationMs = zoneDurationMinutes * 60_000L;
                }

                var desiredStateId = await UpdateDesiredStateAsync(bucket, key, tableName, doc =>
                {
                    doc.BootId = request.BootId;
                    doc.ZoneBoostDurationMs[zone - 1] = durationMs;
                    doc.ZoneBoostRequestedAtUtc[zone - 1] = request.Cancel ? null : DateTimeOffset.UtcNow;
                });

                return Results.Text(desiredStateId, "text/plain");
            }

            if (request.DesiredState is string desiredState)
            {
                if (desiredState is not ("none" or "on" or "off"))
                {
                    return Results.BadRequest("desired-state must be one of: none, on, off");
                }

                long hotWaterDurationMs = 0;
                if (desiredState == "on")
                {
                    if (request.DurationMinutes is not int hotWaterDurationMinutes || !AllowedBoostMinutes.Contains(hotWaterDurationMinutes))
                    {
                        return Results.BadRequest($"duration-minutes is required and must be one of: {string.Join(", ", AllowedBoostMinutes)}");
                    }

                    hotWaterDurationMs = hotWaterDurationMinutes * 60_000L;
                }

                var desiredStateId = await UpdateDesiredStateAsync(bucket, key, tableName, doc =>
                {
                    doc.BootId = request.BootId;
                    doc.HotWater = desiredState;
                    doc.HotWaterDurationMs = hotWaterDurationMs;
                    doc.HotWaterRequestedAtUtc = desiredState == "on" ? DateTimeOffset.UtcNow : null;
                });

                return Results.Text(desiredStateId, "text/plain");
            }

            return Results.BadRequest("Provide either desired-state (hot water) or zone (zone boost) to update.");
        });
    }

    // Shared read-modify-write for every route that changes part of the
    // desired-state object: GET the current object (404 treated as "no
    // object yet, start from an all-off default" - mirrors the Pico's own
    // "404 is a valid empty state" handling), apply the caller's mutation,
    // mint a fresh desired-state-id for the whole regenerated document, and
    // PutObject conditional on the ETag just read. A 412 means someone else
    // wrote in between (another zone boost, a concurrent hot-water toggle)
    // - retry the whole thing rather than clobbering it. No DynamoDB lock
    // table needed: S3's native conditional-write support (If-Match) is a
    // real compare-and-swap against the object itself, and contention here
    // is close to zero (one household, at most a couple of phones).
    //
    // Also refreshes ClockAdjustSeconds on every write, whatever it's for -
    // there's no dedicated "sync" write (see QUACK.md's "Clock sync"
    // section), so this is the only place that value ever gets recomputed.
    // Queried once, not once per retry attempt - a slightly-stale read of
    // the latest heartbeat on a rare S3 conflict retry doesn't matter, the
    // whole point of a delta (rather than an absolute time) is that it's
    // still a good correction even when it's not perfectly fresh.
    private static async Task<string> UpdateDesiredStateAsync(string bucket, string key, string statusTableName, Action<DesiredStateDocument> mutate)
    {
        var latestStatus = await DynamoDb.QueryAsync(new QueryRequest
        {
            TableName = statusTableName,
            KeyConditionExpression = "origin = :origin",
            ExpressionAttributeValues = new Dictionary<string, AttributeValue>
            {
                [":origin"] = new AttributeValue { S = Origin },
            },
            ScanIndexForward = false,
            Limit = 1,
        });
        var picoReportedTime = latestStatus.Items.Count > 0 && latestStatus.Items[0].TryGetValue("time", out var timeAttribute)
            ? timeAttribute.S
            : null;
        var clockAdjustSeconds = ClockSync.ComputeAdjustSeconds(DateTimeOffset.UtcNow, picoReportedTime);

        for (var attempt = 1; attempt <= MaxDesiredStateWriteAttempts; attempt++)
        {
            DesiredStateDocument document;
            string? etag;

            try
            {
                var existing = await S3.GetObjectAsync(bucket, key);
                using var reader = new StreamReader(existing.ResponseStream);
                document = DesiredStateDocument.Parse(await reader.ReadToEndAsync());
                etag = existing.ETag;
            }
            catch (AmazonS3Exception ex) when (ex.StatusCode == System.Net.HttpStatusCode.NotFound)
            {
                document = new DesiredStateDocument();
                etag = null;
            }

            // Sweep before applying this write's own change, so any other
            // override that's gone stale since it was last written is
            // cleared out here rather than being carried forward into yet
            // another document that still says it's active.
            document.ExpireStaleEntries(DateTimeOffset.UtcNow);

            if (clockAdjustSeconds is { } freshClockAdjustSeconds)
            {
                document.ClockAdjustSeconds = freshClockAdjustSeconds;
            }

            mutate(document);

            // Epoch milliseconds, zero-padded to a fixed width so plain
            // string comparison agrees with numeric order, plus a GUID
            // suffix to break ties between writes landing in the same
            // millisecond - see QUACK.md's desired-state-id definition.
            // 16 digits comfortably outlives epoch-ms (until the year 5138).
            var desiredStateId = $"{DateTimeOffset.UtcNow.ToUnixTimeMilliseconds():D16}{Guid.NewGuid():N}";

            var putRequest = new PutObjectRequest
            {
                BucketName = bucket,
                Key = key,
                ContentBody = document.Serialize(desiredStateId),
            };

            if (etag != null)
            {
                putRequest.IfMatch = etag;
            }
            else
            {
                // Fail rather than silently overwriting a write that landed
                // between our GetObject 404 and this PutObject.
                putRequest.IfNoneMatch = "*";
            }

            try
            {
                await S3.PutObjectAsync(putRequest);
                return desiredStateId;
            }
            catch (AmazonS3Exception ex) when (ex.StatusCode == System.Net.HttpStatusCode.PreconditionFailed && attempt < MaxDesiredStateWriteAttempts)
            {
                // Someone else wrote in between - loop back and retry
                // against whatever is there now.
            }
        }

        throw new InvalidOperationException($"Failed to update desired-state after {MaxDesiredStateWriteAttempts} attempts due to concurrent writes.");
    }
}

// JSON property names mirror QUACK.md's own field names (boot-id,
// desired-state) rather than being camelCased, so the app can pass through
// values it read verbatim from GET /status/latest without translating keys.
// DesiredState and Zone are both optional, and mutually exclusive in
// practice - a single request updates one part of the overall desired
// state (hot water, via DesiredState, or one zone boost, via Zone), never
// both. Zone is the same 1-5 numbering as QUACK's z1..z5/zone-boost-1..5 -
// no separate zone-id scheme. Cancel only applies alongside Zone, and
// defaults to false so a normal boost request can omit it entirely.
// DurationMinutes is required alongside Zone (unless Cancel) and alongside
// DesiredState "on" - see Routes.AllowedBoostMinutes.
public record SetDesiredStateRequest(
    [property: System.Text.Json.Serialization.JsonPropertyName("boot-id")] string BootId,
    [property: System.Text.Json.Serialization.JsonPropertyName("desired-state")] string? DesiredState = null,
    [property: System.Text.Json.Serialization.JsonPropertyName("zone")] int? Zone = null,
    [property: System.Text.Json.Serialization.JsonPropertyName("cancel")] bool Cancel = false,
    [property: System.Text.Json.Serialization.JsonPropertyName("duration-minutes")] int? DurationMinutes = null);
