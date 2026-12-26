param(
    [string]$TableName,
    [string]$Origin = "central-heating",
    [int]$Days = 14,
    [string]$StartTime,
    [string]$EndTime,
    [int]$GapThresholdSeconds = 90,
    [string]$OutCsv = "status-history.csv",
    [string]$EventsCsv = "status-history-events.csv",
    [string]$Region
)

# Read-only diagnostic: dumps STATUS_TABLE_NAME (see dynamodb.tf) for the
# given time range and flags three kinds of event, purely from what the
# Pico/bridge have already been reporting - no new instrumentation needed:
#   GAP                    - no heartbeat relayed for longer than
#                             -GapThresholdSeconds (normal cadence is ~30s,
#                             per udp-lambda-bridge/main.c's
#                             STATUS_POST_INTERVAL_SECONDS) - the bridge was
#                             down, stuck, or the Pico itself was offline.
#   PICO_REBOOT            - boot-id changed between consecutive items - the
#                             Pico itself restarted (distinct from the bridge
#                             restarting).
#   FULFILLED_STATE_CHANGED - fulfilled-state-id changed - exactly when a
#                             desired-state write was actually applied.
# All three only ever compare adjacent rows in time order, so a single pass
# over the sorted data is enough.

$ErrorActionPreference = "Stop"

aws sts get-caller-identity --output json | Out-Null
if ($LASTEXITCODE -ne 0)
{
    throw "Not logged in to AWS CLI (or it's not installed) - run 'aws sso login' / 'aws configure' first."
}

if (-not $TableName)
{
    Write-Host "No -TableName given, looking for a table ending in '-status' ..." -ForegroundColor Cyan
    $tablesJson = aws dynamodb list-tables --output json
    if ($LASTEXITCODE -ne 0) { throw "aws dynamodb list-tables failed" }
    $candidates = @(($tablesJson | ConvertFrom-Json).TableNames | Where-Object { $_ -like "*-status" })
    if ($candidates.Count -eq 0) { throw "No table ending in '-status' found - pass -TableName explicitly." }
    if ($candidates.Count -gt 1) { throw "Multiple candidate tables found: $($candidates -join ', ') - pass -TableName explicitly." }
    $TableName = $candidates[0]
    Write-Host "Using table: $TableName" -ForegroundColor Green
}

if (-not $StartTime)
{
    $StartTime = (Get-Date).ToUniversalTime().AddDays(-$Days).ToString("yyyy-MM-ddTHH:mm:ss.fffZ")
}
if (-not $EndTime)
{
    $EndTime = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ss.fffZ")
}

Write-Host "Querying $TableName for origin='$Origin', received_at in [$StartTime, $EndTime] ..." -ForegroundColor Cyan

# file:// input for expression-attribute-values, not an inline JSON string -
# sidesteps PowerShell's quoting of nested double quotes entirely. "origin"
# needs no #-alias: Routes.cs's own MapLatestStatus query already uses it
# unaliased, so it isn't a reserved word DynamoDB would reject.
$valuesFile = Join-Path $env:TEMP "inspect-status-history-values.json"
@{
    ":origin" = @{ S = $Origin }
    ":from"   = @{ S = $StartTime }
    ":to"     = @{ S = $EndTime }
} | ConvertTo-Json -Depth 5 | Set-Content -Path $valuesFile -Encoding utf8

$regionArgs = @()
if ($Region) { $regionArgs = @("--region", $Region) }

try
{
    $rawJson = aws dynamodb query `
        --table-name $TableName `
        --key-condition-expression "origin = :origin AND received_at BETWEEN :from AND :to" `
        --expression-attribute-values "file://$valuesFile" `
        --output json `
        @regionArgs
}
finally
{
    Remove-Item $valuesFile -ErrorAction SilentlyContinue
}

if ($LASTEXITCODE -ne 0) { throw "aws dynamodb query failed" }

# AWS CLI auto-paginates Query by default and folds every page into one
# Items array, so this already has the full range in one go regardless of
# how many items that is.
$result = $rawJson | ConvertFrom-Json

if (-not $result.Items -or $result.Items.Count -eq 0)
{
    Write-Warning "No items found for origin='$Origin' in that time range. Wrong table/origin, or genuinely nothing reported in that window."
    return
}

# DynamoDB's JSON shape wraps every attribute as { "S": "..." } or
# { "N": "..." } - flatten each item down to plain key/value so the rest of
# this script can just use normal property access.
function ConvertFrom-DynamoItem($item)
{
    $flat = [ordered]@{}
    foreach ($prop in $item.PSObject.Properties)
    {
        $value = $prop.Value
        if ($null -ne $value.S) { $flat[$prop.Name] = $value.S }
        elseif ($null -ne $value.N) { $flat[$prop.Name] = $value.N }
    }
    [PSCustomObject]$flat
}

$allRows = @($result.Items | ForEach-Object { ConvertFrom-DynamoItem $_ })

# InvariantCulture + TryParse rather than a culture-sensitive Parse: some
# items in the table predate the current ISO-8601 format (e.g. an older
# Lambda version, or a hand-crafted test write) and a day/month-ambiguous
# string like "12/13/2026 00:00:02" either throws or silently misparses
# under the shell's current culture. A row that still won't parse is a
# finding in its own right, not something to crash on or hide.
function ConvertTo-ParsedTimestamp([string]$value)
{
    $parsed = [DateTimeOffset]::MinValue
    $ok = [DateTimeOffset]::TryParse(
        $value,
        [System.Globalization.CultureInfo]::InvariantCulture,
        [System.Globalization.DateTimeStyles]::AssumeUniversal -bor [System.Globalization.DateTimeStyles]::AdjustToUniversal,
        [ref]$parsed)
    if ($ok) { return $parsed }
    return $null
}

foreach ($row in $allRows)
{
    $row | Add-Member -NotePropertyName ReceivedAtParsed -NotePropertyValue (ConvertTo-ParsedTimestamp $row.received_at)
}

$unparseable = @($allRows | Where-Object { -not $_.ReceivedAtParsed })
$rows = @($allRows | Where-Object { $_.ReceivedAtParsed } | Sort-Object ReceivedAtParsed)

# Every event is shaped with this same full set of columns (unused ones
# left blank) rather than just whatever that event type needs - Export-Csv
# derives its header from the first object in the list, so a mixed list of
# differently-shaped objects would silently drop whichever columns the
# first object didn't happen to have (e.g. a GAP-shaped first row would
# blank out every PICO_REBOOT's OldBootId/NewBootId in the CSV).
function New-Event([hashtable]$fields)
{
    $full = [ordered]@{
        Type       = $null
        At         = $null
        From       = $null
        To         = $null
        GapSeconds = $null
        OldBootId  = $null
        NewBootId  = $null
        OldId      = $null
        NewId      = $null
        Value      = $null
    }
    foreach ($key in $fields.Keys) { $full[$key] = $fields[$key] }
    [PSCustomObject]$full
}

$events = New-Object System.Collections.Generic.List[object]
foreach ($row in $unparseable)
{
    $events.Add((New-Event @{ Type = "UNPARSEABLE_TIMESTAMP"; Value = $row.received_at }))
}

$previous = $null

foreach ($row in $rows)
{
    $receivedAt = $row.ReceivedAtParsed

    if ($previous)
    {
        $gapSeconds = ($receivedAt - $previous.ReceivedAtParsed).TotalSeconds
        if ($gapSeconds -gt $GapThresholdSeconds)
        {
            $events.Add((New-Event @{
                Type       = "GAP"
                From       = $previous.received_at
                To         = $row.received_at
                GapSeconds = [math]::Round($gapSeconds, 1)
            }))
        }

        if ($previous.'boot-id' -and $row.'boot-id' -and $previous.'boot-id' -ne $row.'boot-id')
        {
            $events.Add((New-Event @{
                Type      = "PICO_REBOOT"
                At        = $row.received_at
                OldBootId = $previous.'boot-id'
                NewBootId = $row.'boot-id'
            }))
        }

        if ($previous.'fulfilled-state-id' -ne $row.'fulfilled-state-id')
        {
            $events.Add((New-Event @{
                Type  = "FULFILLED_STATE_CHANGED"
                At    = $row.received_at
                OldId = $previous.'fulfilled-state-id'
                NewId = $row.'fulfilled-state-id'
            }))
        }
    }

    $previous = $row
}

$allRows | Select-Object * -ExcludeProperty ReceivedAtParsed | Export-Csv -Path $OutCsv -NoTypeInformation
$events | Export-Csv -Path $EventsCsv -NoTypeInformation

Write-Host ""
Write-Host "$($rows.Count) status items, $($events.Count) flagged events, from $($rows[0].received_at) to $($rows[-1].received_at)" -ForegroundColor Green
Write-Host "Full data: $OutCsv"
Write-Host "Flagged events: $EventsCsv"
Write-Host ""

if ($events.Count -gt 0)
{
    $events | Format-Table -AutoSize
}
else
{
    Write-Host "No gaps over ${GapThresholdSeconds}s, no boot-id changes, no fulfilled-state-id changes in this range." -ForegroundColor Green
}
